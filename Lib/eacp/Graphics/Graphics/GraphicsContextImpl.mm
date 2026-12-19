#include "GraphicsContextImpl.h"
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>

#include "../Image/Image.h"
#include "../Layers/NativeLayer.h"
#include "../View/View.h"

#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/Async.h>

#include <cmath>
#include <memory>

namespace eacp::Graphics
{

void drawImageInContext(CGContextRef ctx, const Image& image, const Rect& dest)
{
    if (!image.isValid())
        return;

    auto byteCount = static_cast<std::size_t>(image.width()) * image.height() * 4;
    auto provider = CFRef<CGDataProviderRef>(CGDataProviderCreateWithData(
        nullptr, image.pixels().data(), byteCount, nullptr));

    auto colorSpace = CFRef<CGColorSpaceRef>(CGColorSpaceCreateDeviceRGB());
    auto bitmapInfo = static_cast<std::uint32_t>(kCGImageAlphaLast)
                      | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big);

    auto cgImage = CFRef<CGImageRef>(
        CGImageCreate(static_cast<std::size_t>(image.width()),
                      static_cast<std::size_t>(image.height()),
                      8,
                      32,
                      static_cast<std::size_t>(image.width()) * 4,
                      colorSpace,
                      bitmapInfo,
                      provider,
                      nullptr,
                      false,
                      kCGRenderingIntentDefault));
    if (!cgImage)
        return;

    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, dest.x, dest.y + dest.h);
    CGContextScaleCTM(ctx, 1.0, -1.0);
    CGContextDrawImage(ctx, CGRectMake(0, 0, dest.w, dest.h), cgImage.get());
    CGContextRestoreGState(ctx);
}

static void compositeView(CGContextRef ctx, View& view, float scale)
{
    auto grouped = view.getOpacity() < 1.0f;
    if (grouped)
    {
        CGContextSetAlpha(ctx, view.getOpacity());
        CGContextBeginTransparencyLayer(ctx, nullptr);
    }

    {
        auto painter = MacOSContext(ctx, true);
        view.paint(painter);
    }

    for (auto* layer: view.getLayers())
    {
        auto* native = (NativeLayer*) layer->getNativeLayer();
        if (native == nullptr)
            continue;

        auto* caLayer = native->nativeLayer;
        if (caLayer == nil || caLayer.isHidden)
            continue;

        auto frame = caLayer.frame;

        CGContextSaveGState(ctx);
        CGContextTranslateCTM(ctx, frame.origin.x, frame.origin.y);
        CGContextSetAlpha(ctx, caLayer.opacity);
        [caLayer renderInContext:ctx];
        CGContextRestoreGState(ctx);
    }

    drawImageInContext(ctx, view.renderNativeContent(scale), view.getLocalBounds());

    for (auto* child: view.getSubviews())
    {
        auto bounds = child->getBounds();

        CGContextSaveGState(ctx);
        CGContextTranslateCTM(ctx, bounds.x, bounds.y);
        CGContextClipToRect(ctx, CGRectMake(0, 0, bounds.w, bounds.h));
        compositeView(ctx, *child, scale);
        CGContextRestoreGState(ctx);
    }

    if (grouped)
        CGContextEndTransparencyLayer(ctx);
}

static CFRef<CGContextRef>
    makeCompositeContext(View& view, const Rect& bounds, float scale)
{
    auto pixelWidth = static_cast<int>(std::lround(bounds.w * scale));
    auto pixelHeight = static_cast<int>(std::lround(bounds.h * scale));

    if (pixelWidth <= 0 || pixelHeight <= 0)
        return nullptr;

    auto colorSpace = CFRef<CGColorSpaceRef>(CGColorSpaceCreateDeviceRGB());
    auto bitmapInfo = static_cast<std::uint32_t>(kCGImageAlphaPremultipliedLast)
                      | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big);

    auto context = CFRef<CGContextRef> {
        CGBitmapContextCreate(nullptr,
                              static_cast<std::size_t>(pixelWidth),
                              static_cast<std::size_t>(pixelHeight),
                              8,
                              0,
                              colorSpace,
                              bitmapInfo)};
    if (!context)
        return nullptr;

    CGContextTranslateCTM(context, 0, pixelHeight);
    CGContextScaleCTM(context, 1.0, -1.0);
    CGContextScaleCTM(context, scale, scale);

    compositeView(context, view, scale);
    return context;
}

static Image imageFromContext(CGContextRef context)
{
    if (context == nullptr)
        return {};

    auto image = CFRef<CGImageRef>(CGBitmapContextCreateImage(context));
    if (!image)
        return {};

    auto error = std::string {};
    return detail::imageFromCGImage(image.get(), error);
}

Image renderLayerToImage(View& view, const Rect& bounds, float scale)
{
    auto context = makeCompositeContext(view, bounds, scale);
    return imageFromContext(context);
}

namespace
{
struct AsyncTarget
{
    View* view;
    Point offset;
    float opacity;
};

void collectAsyncContent(View& view,
                         Point offset,
                         float opacity,
                         Vector<AsyncTarget>& out)
{
    auto effectiveOpacity = opacity * view.getOpacity();

    if (view.hasAsyncContent())
        out.push_back({&view, offset, effectiveOpacity});

    for (auto* child: view.getSubviews())
    {
        auto bounds = child->getBounds();
        collectAsyncContent(*child,
                            {offset.x + bounds.x, offset.y + bounds.y},
                            effectiveOpacity,
                            out);
    }
}

struct AsyncComposite
{
    CFRef<CGContextRef> context;
    Threads::AsyncPromise<Image> promise;
    int remaining = 0;
};
} // namespace

Threads::Async<Image>
    renderViewToImageAsync(View& view, const Rect& bounds, float scale)
{
    auto state = std::make_shared<AsyncComposite>();
    auto result = state->promise.get();

    state->context = makeCompositeContext(view, bounds, scale);
    if (!state->context)
    {
        state->promise.resolve({});
        return result;
    }

    auto targets = Vector<AsyncTarget> {};
    collectAsyncContent(view, {0.f, 0.f}, 1.0f, targets);

    if (targets.empty())
    {
        state->promise.resolve(imageFromContext(state->context));
        return result;
    }

    state->remaining = static_cast<int>(targets.size());

    for (auto& target: targets)
    {
        auto* webView = target.view;
        auto dest = Rect {target.offset.x,
                          target.offset.y,
                          webView->getBounds().w,
                          webView->getBounds().h};
        auto opacity = target.opacity;

        webView->captureAsyncContent(
            scale,
            [state, dest, opacity](Image webImage)
            {
                CGContextSaveGState(state->context);
                CGContextSetAlpha(state->context, opacity);
                drawImageInContext(state->context, webImage, dest);
                CGContextRestoreGState(state->context);

                if (--state->remaining == 0)
                    state->promise.resolve(imageFromContext(state->context));
            });
    }

    return result;
}

static CFRef<CGColorSpaceRef> getColorSpace()
{
    return {CGColorSpaceCreateDeviceRGB()};
}

static CFRef<CGColorRef> getColorRef(const Color& c)
{
    auto colorSpace = getColorSpace();

    CGFloat components[4] = {c.r, c.g, c.b, c.a};
    return CGColorCreate(colorSpace, components);
}

MacOSContext::MacOSContext(CGContextRef contextToUse, bool forSnapshot)
    : context(contextToUse)
    , currentColor {1.0f, 1.0f, 1.0f, 1.0f}
{
    snapshotMode = forSnapshot;
    saveState();
}

MacOSContext::~MacOSContext()
{
    restoreState();
}

void MacOSContext::saveState()
{
    CGContextSaveGState(context);
}

void MacOSContext::restoreState()
{
    CGContextRestoreGState(context);
}

void MacOSContext::translate(float x, float y)
{
    CGContextTranslateCTM(context, x, y);
}

void MacOSContext::scale(float x, float y)
{
    CGContextScaleCTM(context, x, y);
}

void MacOSContext::rotate(float angle)
{
    CGContextRotateCTM(context, angle);
}

void MacOSContext::fillRect(const Rect& r)
{
    CGContextFillRect(context, toCGRect(r));
}

void MacOSContext::setColor(const Color& color)
{
    currentColor = color;
    CGContextSetRGBFillColor(context, color.r, color.g, color.b, color.a);
    CGContextSetRGBStrokeColor(context, color.r, color.g, color.b, color.a);
}

void MacOSContext::fillRoundedRect(const Rect& r, float radius)
{
    auto p = Path();
    p.addRoundedRect(r, radius);
    fillPath(p);
}

void MacOSContext::setCurrentPath(const Path& p)
{
    CGContextAddPath(context, (CGPathRef) p.getHandle());
}

void MacOSContext::fillPath(const Path& p)
{
    setCurrentPath(p);
    CGContextFillPath(context);
}

void MacOSContext::setLineWidth(float width)
{
    CGContextSetLineWidth(context, width);
}

void MacOSContext::strokeRect(const Rect& r)
{
    CGContextStrokeRect(context, toCGRect(r));
}

void MacOSContext::strokePath(const Path& p)
{
    setCurrentPath(p);
    CGContextStrokePath(context);
}

void MacOSContext::drawLine(const Point& start, const Point& end)
{
    auto p = Path();
    p.moveTo(start);
    p.lineTo(end);
    strokePath(p);
}

void MacOSContext::drawText(const std::string& text,
                            const Point& position,
                            const Font& font)
{
    if (text.empty())
        return;

    auto ctFont = (CTFontRef) font.getHandle();

    if (!ctFont)
        return;

    auto cfString = Strings::toCFString(text);

    CFRef<CFMutableAttributedStringRef> attrString(
        CFAttributedStringCreateMutable(nullptr, 0));

    CFAttributedStringReplaceString(attrString, CFRangeMake(0, 0), cfString);
    CFAttributedStringSetAttribute(attrString,
                                   CFRangeMake(0, CFStringGetLength(cfString)),
                                   kCTFontAttributeName,
                                   ctFont);

    auto textColor = getColorRef(currentColor);

    CFAttributedStringSetAttribute(attrString,
                                   CFRangeMake(0, CFStringGetLength(cfString)),
                                   kCTForegroundColorAttributeName,
                                   textColor);


    CFRef<CTLineRef> line(CTLineCreateWithAttributedString(attrString));

    CGContextSetTextMatrix(context, CGAffineTransformIdentity);

    CGContextTranslateCTM(context, position.x, position.y);
    CGContextScaleCTM(context, 1.0, -1.0);

    CTLineDraw(line, context);

    CGContextScaleCTM(context, 1.0, -1.0);
    CGContextTranslateCTM(context, -position.x, -position.y);
}

} // namespace eacp::Graphics
