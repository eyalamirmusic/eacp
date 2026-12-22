#include "View.h"
#include "FileDragOut-Windows.h"
#include "../Graphics/GraphicsContext.h"
#include <eacp/Core/Utils/Strings.h>
#include "../Image/Image.h"
#include "../Image/ImageOps.h"
#include "../Layers/NativeLayer-Windows.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Singleton.h>

#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_set>

namespace eacp::Graphics
{

HWND findHostHwndForView(View* view);
void refreshHostCursor(HWND hwnd);

namespace
{
using Microsoft::WRL::ComPtr;

View* fileDragSource = nullptr;

struct BackingSurface
{
    virtual ~BackingSurface() = default;
    virtual ID2D1DeviceContext* beginDraw(D2D1::Matrix3x2F& baseTransform) = 0;
    virtual void endDraw() = 0;
    virtual bool hasSurface() const = 0;
};

constexpr float radiansToDegrees = 57.29577951308232f;

class D2DContext final : public Context
{
public:
    explicit D2DContext(BackingSurface& targetToUse, bool isSnapshotToUse = false)
        : target(&targetToUse)
    {
        snapshotMode = isSnapshotToUse;
    }

    // Draws into a context the caller has opened and will close.
    D2DContext(ID2D1DeviceContext* dcToUse, const D2D1::Matrix3x2F& baseToUse)
        : dc(dcToUse)
        , baseTransform(baseToUse)
        , adopted(true)
    {
        snapshotMode = true;
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush.GetAddressOf());
        applyColor();
        drawing = true;
    }

    ~D2DContext() override { finish(); }

    bool ensureDrawing()
    {
        if (drawing)
            return true;
        if (failed)
            return false;

        dc = target->beginDraw(baseTransform);

        if (!dc)
        {
            failed = true;
            return false;
        }

        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush.GetAddressOf());

        applyColor();

        drawing = true;
        return true;
    }

    void finish()
    {
        if (!drawing)
            return;

        if (!adopted)
            target->endDraw();

        brush.Reset();
        dc = nullptr;
        drawing = false;
    }

    void saveState() override
    {
        savedStates.push_back({userTransform, currentColor, lineWidth});
    }

    void restoreState() override
    {
        if (savedStates.empty())
            return;

        auto& state = savedStates.back();
        userTransform = state.transform;
        currentColor = state.color;
        lineWidth = state.lineWidth;
        savedStates.pop_back();
        applyColor();
    }

    void translate(float x, float y) override
    {
        userTransform = D2D1::Matrix3x2F::Translation(x, y) * userTransform;
    }

    void scale(float x, float y) override
    {
        userTransform = D2D1::Matrix3x2F::Scale(x, y) * userTransform;
    }

    void rotate(float angleRadians) override
    {
        userTransform = D2D1::Matrix3x2F::Rotation(angleRadians * radiansToDegrees)
                        * userTransform;
    }

    void setColor(const Color& color) override
    {
        currentColor = color;
        applyColor();
    }

    void fillRect(const Rect& rect) override
    {
        if (!ensureDrawing())
            return;

        applyTransform();
        dc->FillRectangle(toD2DRect(rect), brush.Get());
    }

    void fillRoundedRect(const Rect& rect, float radius) override
    {
        if (!ensureDrawing())
            return;

        applyTransform();
        auto fitted = clampedCornerRadius(rect, radius);
        dc->FillRoundedRectangle(D2D1::RoundedRect(toD2DRect(rect), fitted, fitted),
                                 brush.Get());
    }

    void setLineWidth(float width) override { lineWidth = width; }

    void strokeRect(const Rect& rect) override
    {
        if (!ensureDrawing())
            return;

        applyTransform();
        dc->DrawRectangle(toD2DRect(rect), brush.Get(), lineWidth);
    }

    void drawLine(const Point& start, const Point& end) override
    {
        if (!ensureDrawing())
            return;

        applyTransform();
        dc->DrawLine(D2D1::Point2F(start.x, start.y),
                     D2D1::Point2F(end.x, end.y),
                     brush.Get(),
                     lineWidth);
    }

    void fillPath(const Path& path) override
    {
        auto* geometry = static_cast<ID2D1Geometry*>(path.getHandle());
        if (!geometry || !ensureDrawing())
            return;

        applyTransform();
        dc->FillGeometry(geometry, brush.Get());
    }

    void strokePath(const Path& path) override
    {
        auto* geometry = static_cast<ID2D1Geometry*>(path.getHandle());
        if (!geometry || !ensureDrawing())
            return;

        applyTransform();
        dc->DrawGeometry(geometry, brush.Get(), lineWidth);
    }

    void drawText(const std::string& text,
                  const Point& position,
                  const Font& font) override
    {
        if (text.empty())
            return;

        auto* format = static_cast<IDWriteTextFormat*>(font.getHandle());
        if (!format || !ensureDrawing())
            return;

        applyTransform();

        auto wide = Strings::widen(text);
        auto fontSize = format->GetFontSize();

        auto approximateAscent = fontSize * 0.8f;
        auto top = position.y - approximateAscent;
        auto layout = D2D1::RectF(
            position.x, top, position.x + 100000.0f, top + fontSize * 4.0f);

        dc->DrawText(wide.c_str(),
                     static_cast<UINT32>(wide.size()),
                     format,
                     layout,
                     brush.Get());
    }

private:
    struct SavedState
    {
        D2D1::Matrix3x2F transform;
        Color color;
        float lineWidth;
    };

    static D2D1_RECT_F toD2DRect(const Rect& rect)
    {
        return D2D1::RectF(rect.x, rect.y, rect.x + rect.w, rect.y + rect.h);
    }

    void applyTransform() { dc->SetTransform(userTransform * baseTransform); }

    void applyColor()
    {
        if (brush)
            brush->SetColor(D2D1::ColorF(
                currentColor.r, currentColor.g, currentColor.b, currentColor.a));
    }

    BackingSurface* target = nullptr;
    ID2D1DeviceContext* dc = nullptr;
    ComPtr<ID2D1SolidColorBrush> brush;

    D2D1::Matrix3x2F baseTransform = D2D1::Matrix3x2F::Identity();
    D2D1::Matrix3x2F userTransform = D2D1::Matrix3x2F::Identity();

    Color currentColor {1.0f, 1.0f, 1.0f, 1.0f};
    float lineWidth = 1.0f;

    Vector<SavedState> savedStates;
    bool drawing = false;
    bool failed = false;
    bool adopted = false;
};

struct PaintTarget
{
    virtual ~PaintTarget() = default;
    virtual void renderBackingStore() = 0;
    virtual HWND paintHost() const = 0;
};

// Main thread only.
std::unordered_set<PaintTarget*>& dirtyViews()
{
    return Singleton::getImmortal<std::unordered_set<PaintTarget*>>();
}
} // namespace

void paintDirtyViewsForHost(HWND host)
{
    auto toPaint = Vector<PaintTarget*> {};

    for (auto* target: dirtyViews())
        if (target->paintHost() == host)
            toPaint.add(target);

    for (auto* target: toPaint)
        dirtyViews().erase(target);

    for (auto* target: toPaint)
        target->renderBackingStore();
}

struct View::Native
    : PaintTarget
    , BackingSurface
{
    Native(View* owner)
        : ownerView(owner)
    {
        ensureVisual();
    }

    ~Native() override
    {
        dirtyViews().erase(this);
        paintSurface.Reset();
        paintVisual.Reset();
        detachFromParent();
        visual.Reset();
    }

    bool ensureVisual()
    {
        auto current = getCompositionGeneration();

        if (generation != current)
        {
            generation = current;
            visual.Reset();
            visual3.Reset();
            paintVisual.Reset();
            paintSurface.Reset();
            surfacePixelWidth = 0;
            surfacePixelHeight = 0;
        }

        if (visual)
            return true;

        auto* device = getCompositionDevice();
        if (!device)
            return false;

        if (FAILED(device->CreateVisual(visual.GetAddressOf())))
        {
            visual.Reset();
            return false;
        }

        visual.As(&visual3);
        return true;
    }

    void repaint()
    {
        dirtyViews().insert(this);

        if (auto host = findHostHwndForView(ownerView))
            InvalidateRect(host, nullptr, FALSE);
    }

    Rect getBounds() const { return bounds; }

    void setBounds(const Rect& newBounds)
    {
        bounds = newBounds;
        updateVisualPosition();
        ownerView->resizeStarted();
        ownerView->resized();
        ownerView->resizeFinished();

        repaint();
    }

    void addSubview(View& view)
    {
        if (visual && view.impl->visual)
        {
            if (view.isVisible())
                view.impl->attachToParent(getVisual());
            else
                view.impl->parentWhileHidden = getVisual();

            view.impl->updateVisualPosition();
        }
    }

    void removeSubview(View& view)
    {
        view.impl->detachFromParent();
        view.impl->parentWhileHidden.Reset();
    }

    void setOpacity(float opacity)
    {
        if (visual3)
        {
            visual3->SetOpacity(opacity);
            commitComposition();
        }
    }

    void setVisible(bool shouldBeVisible)
    {
        if (shouldBeVisible)
        {
            if (parentWhileHidden)
            {
                auto restored = parentWhileHidden;
                parentWhileHidden.Reset();
                attachToParent(restored.Get());
            }
        }
        else if (parent)
        {
            parentWhileHidden = parent;
            detachFromParent();
        }
    }

    void attachToParent(IDCompositionVisual2* parentVisual)
    {
        if (parentVisual && visual)
        {
            insertVisualAtTop(parentVisual, visual.Get());
            parent = parentVisual;
            commitComposition();
        }
    }

    void detachFromParent()
    {
        if (parent && visual)
        {
            parent->RemoveVisual(visual.Get());
            parent.Reset();
            commitComposition();
        }
    }

    void updateVisualPosition()
    {
        if (visual)
        {
            visual->SetOffsetX(bounds.x);
            visual->SetOffsetY(bounds.y);
        }
    }

    IDCompositionVisual2* getVisual() { return visual.Get(); }

    Point getMousePosition() const
    {
        POINT pt;
        GetCursorPos(&pt);

        auto host = findHostHwndForView(ownerView);
        if (!host)
            return Point(static_cast<float>(pt.x), static_cast<float>(pt.y));

        ScreenToClient(host, &pt);
        auto dpiScale = static_cast<float>(GetDpiForWindow(host)) / 96.f;
        auto local = Point(static_cast<float>(pt.x) / dpiScale,
                           static_cast<float>(pt.y) / dpiScale);

        for (auto* view = ownerView; view != nullptr; view = view->getParent())
        {
            auto viewBounds = view->getBounds();
            local.x -= viewBounds.x;
            local.y -= viewBounds.y;
        }

        return local;
    }

    float hostDpiScale() const
    {
        if (auto host = findHostHwndForView(ownerView))
            return static_cast<float>(GetDpiForWindow(host)) / 96.f;

        return NativeLayerBase::systemDpiScale();
    }

    void renderBackingStore() override
    {
        D2DContext context(*this);

        if (hasSurface())
            context.ensureDrawing();

        ownerView->paint(context);
        context.finish();
    }

    HWND paintHost() const override { return findHostHwndForView(ownerView); }

    bool hasSurface() const override { return paintSurface != nullptr; }

    ID2D1DeviceContext* beginDraw(D2D1::Matrix3x2F& baseTransform) override
    {
        if (!ensurePaintSurface())
            return nullptr;

        POINT offset {};
        paintDc.Reset();
        RECT updateRect = {0, 0, surfacePixelWidth, surfacePixelHeight};

        auto hr = paintSurface->BeginDraw(
            &updateRect, IID_PPV_ARGS(paintDc.GetAddressOf()), &offset);

        if (FAILED(hr) || !paintDc)
        {
            handleDeviceLossIfNeeded(hr);
            return nullptr;
        }

        auto dpiScale = hostDpiScale();
        baseTransform =
            D2D1::Matrix3x2F::Scale(dpiScale, dpiScale)
            * D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),
                                            static_cast<float>(offset.y));
        return paintDc.Get();
    }

    void endDraw() override
    {
        if (paintSurface && paintDc)
        {
            paintDc->SetTransform(D2D1::Matrix3x2F::Identity());
            paintSurface->EndDraw();
        }

        paintDc.Reset();
    }

    bool ensurePaintSurface()
    {
        if (!ensureVisual())
            return false;

        auto b = ownerView->getBounds();
        if (b.w <= 0 || b.h <= 0)
            return false;

        auto dpiScale = hostDpiScale();
        auto pixelWidth = static_cast<int>(b.w * dpiScale);
        auto pixelHeight = static_cast<int>(b.h * dpiScale);
        if (pixelWidth <= 0 || pixelHeight <= 0)
            return false;

        auto* device = getCompositionDevice();
        if (!device)
            return false;

        if (!paintVisual)
        {
            if (FAILED(device->CreateVisual(paintVisual.GetAddressOf())))
            {
                paintVisual.Reset();
                return false;
            }

            insertVisualAtBottom(visual.Get(), paintVisual.Get());
        }

        if (!paintSurface || surfacePixelWidth != pixelWidth
            || surfacePixelHeight != pixelHeight)
        {
            paintSurface.Reset();

            auto hr = device->CreateSurface(static_cast<UINT>(pixelWidth),
                                            static_cast<UINT>(pixelHeight),
                                            DXGI_FORMAT_B8G8R8A8_UNORM,
                                            DXGI_ALPHA_MODE_PREMULTIPLIED,
                                            paintSurface.GetAddressOf());

            if (FAILED(hr))
            {
                handleDeviceLossIfNeeded(hr);
                paintSurface.Reset();
                return false;
            }

            paintVisual->SetContent(paintSurface.Get());
            surfacePixelWidth = pixelWidth;
            surfacePixelHeight = pixelHeight;
        }

        if (dpiScale > 0.f)
            paintVisual->SetTransform(
                D2D1::Matrix3x2F::Scale(1.f / dpiScale, 1.f / dpiScale));

        return true;
    }

    View* ownerView;
    Rect bounds;

    ComPtr<IDCompositionVisual2> visual;
    ComPtr<IDCompositionVisual3> visual3;
    ComPtr<IDCompositionVisual2> parent;

    ComPtr<IDCompositionVisual2> parentWhileHidden;

    ComPtr<IDCompositionVisual2> paintVisual;
    ComPtr<IDCompositionSurface> paintSurface;
    ComPtr<ID2D1DeviceContext> paintDc;

    uint64_t generation = 0;
    int surfacePixelWidth = 0;
    int surfacePixelHeight = 0;
};

View::View()
    : impl(this)
{
}

View::~View()
{
    if (fileDragSource == this)
        fileDragSource = nullptr;

    for (auto* layer: getLayers())
        layer->detachFromLayer();

    removeFromParent();
    detachSubviews();
}

void* View::getHandle()
{
    return impl->getVisual();
}

void View::repaint()
{
    impl->repaint();
}

void View::setOpacity(float opacityToUse)
{
    opacity = opacityToUse;
    impl->setOpacity(opacityToUse);
}

void View::setVisible(bool shouldBeVisible)
{
    if (visible == shouldBeVisible)
        return;

    visible = shouldBeVisible;
    impl->setVisible(shouldBeVisible);
    notifyVisibilityChanged(shouldBeVisible);
}

Rect View::getBounds() const
{
    return impl->getBounds();
}

void View::setBounds(const Rect& bounds)
{
    impl->setBounds(bounds);
}

Point View::getMousePosition() const
{
    return impl->getMousePosition();
}

void View::setMouseCursor(const MouseCursor& cursor)
{
    if (currentCursor == cursor)
        return;

    currentCursor = cursor;
    refreshHostCursor(findHostHwndForView(this));
}

View& View::setAcceptsFileDrops(bool value)
{
    properties.acceptsFileDrops = value;
    return *this;
}

bool View::startFileDrag(const Vector<std::string>& paths,
                         const FileDragOptions& options)
{
    auto host = findHostHwndForView(this);

    if (paths.empty() || fileDragSource != nullptr || host == nullptr)
        return false;

    auto oleResult = OleInitialize(nullptr);

    if (FAILED(oleResult))
        return false;

    auto dataObject = createFileDataObject(paths);

    if (!dataObject)
    {
        OleUninitialize();
        return false;
    }

    auto onFinished = options.onFinished;
    DWORD allowedEffects =
        options.canMove ? DROPEFFECT_COPY | DROPEFFECT_MOVE : DROPEFFECT_COPY;
    DWORD effect = DROPEFFECT_NONE;

    fileDragSource = this;
    auto dragResult =
        SHDoDragDrop(host, dataObject.Get(), nullptr, allowedEffects, &effect);
    auto sourceSurvived = fileDragSource == this;
    fileDragSource = nullptr;

    dataObject.Reset();
    OleUninitialize();

    if (onFinished && sourceSurvived)
    {
        auto result = fileDragResultFor(dragResult, effect);
        Threads::callAsync([onFinished, result] { onFinished(result); });
    }

    return true;
}

void View::focus()
{
    takeKeyFocus();
}

bool View::hasFocus() const
{
    return holdsKeyFocus();
}

void* View::getNativeLayer()
{
    return impl->getVisual();
}

namespace
{
struct OffscreenComposite
{
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<ID2D1Bitmap1> target;
    int pixelWidth = 0;
    int pixelHeight = 0;

    bool valid() const { return dc && target; }
};

OffscreenComposite makeOffscreenComposite(const Rect& bounds, float scale)
{
    auto composite = OffscreenComposite {};
    composite.pixelWidth = static_cast<int>(std::lround(bounds.w * scale));
    composite.pixelHeight = static_cast<int>(std::lround(bounds.h * scale));

    if (composite.pixelWidth <= 0 || composite.pixelHeight <= 0)
        return composite;

    if (getD2DDevice() == nullptr)
        retryDeviceRecoveryIfDue();

    auto* device = getD2DDevice();
    if (!device)
        return composite;

    auto hr = Detail::takeInjectedDeviceFault(
        Detail::DeviceFault::SnapshotCreateDeviceContext);

    if (SUCCEEDED(hr))
        hr = device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                         composite.dc.GetAddressOf());

    if (FAILED(hr))
    {
        handleDeviceLossIfNeeded(hr);
        return {};
    }

    auto properties =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
                                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                  D2D1_ALPHA_MODE_PREMULTIPLIED));

    auto size = D2D1::SizeU(static_cast<UINT>(composite.pixelWidth),
                            static_cast<UINT>(composite.pixelHeight));

    hr = composite.dc->CreateBitmap(
        size, nullptr, 0, &properties, composite.target.GetAddressOf());

    if (FAILED(hr))
    {
        handleDeviceLossIfNeeded(hr);
        return {};
    }

    composite.dc->SetTarget(composite.target.Get());
    composite.dc->BeginDraw();
    composite.dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    return composite;
}

struct LazySnapshotSurface final : BackingSurface
{
    LazySnapshotSurface(const Rect& boundsToUse, float scaleToUse)
        : bounds(boundsToUse)
        , scale(scaleToUse)
    {
    }

    ID2D1DeviceContext* beginDraw(D2D1::Matrix3x2F& baseTransform) override
    {
        if (!open())
            return nullptr;

        baseTransform = transform();
        return composite.dc.Get();
    }

    void endDraw() override {}
    bool hasSurface() const override { return composite.valid(); }

    bool open()
    {
        if (!attempted)
        {
            attempted = true;
            composite = makeOffscreenComposite(bounds, scale);
        }

        return composite.valid();
    }

    bool failedToOpen() const { return attempted && !composite.valid(); }

    D2D1::Matrix3x2F transform() const
    {
        return D2D1::Matrix3x2F::Scale(scale, scale);
    }

    bool isWholePixels() const
    {
        auto width = bounds.w * scale;
        auto height = bounds.h * scale;

        return width >= 1.0f && height >= 1.0f && width == std::floor(width)
               && height == std::floor(height);
    }

    bool isCoveredBy(const Image& image) const
    {
        return image.isValid()
               && static_cast<float>(image.width()) == bounds.w * scale
               && static_cast<float>(image.height()) == bounds.h * scale;
    }

    Rect bounds;
    float scale = 1.0f;
    OffscreenComposite composite;
    bool attempted = false;
};

void drawImageIntoContext(ID2D1DeviceContext* dc,
                          const Image& image,
                          const Rect& dest,
                          const D2D1::Matrix3x2F& transform,
                          float opacity)
{
    if (!image.isValid())
        return;

    auto width = image.width();
    auto height = image.height();
    const auto& pixels = image.pixels();

    auto bgra = Vector<std::uint32_t>(width * height);

    for (auto i = 0; i < bgra.size(); ++i)
    {
        auto r = pixels[i * 4 + 0];
        auto g = pixels[i * 4 + 1];
        auto b = pixels[i * 4 + 2];
        auto a = pixels[i * 4 + 3];

        auto premul = [&](std::uint8_t c) -> std::uint32_t
        { return static_cast<std::uint32_t>((c * a + 127) / 255); };

        bgra[i] = (static_cast<std::uint32_t>(a) << 24) | (premul(r) << 16)
                  | (premul(g) << 8) | premul(b);
    }

    auto properties = D2D1::BitmapProperties(D2D1::PixelFormat(
        DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(dc->CreateBitmap(
            D2D1::SizeU(static_cast<UINT>(width), static_cast<UINT>(height)),
            bgra.data(),
            static_cast<UINT32>(width) * 4,
            properties,
            bitmap.GetAddressOf())))
        return;

    dc->SetTransform(transform);
    auto d = D2D1::RectF(dest.x, dest.y, dest.x + dest.w, dest.y + dest.h);
    dc->DrawBitmap(bitmap.Get(), d, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

// Balanced by a PopLayer.
void pushOpacityLayer(ID2D1DeviceContext* dc,
                      const D2D1::Matrix3x2F& transform,
                      float opacity)
{
    auto params = D2D1::LayerParameters1();
    params.opacity = opacity;
    dc->SetTransform(transform);
    dc->PushLayer(params, nullptr);
}

void compositeView(ID2D1DeviceContext* dc,
                   View& view,
                   const D2D1::Matrix3x2F& transform,
                   float scale);

bool isDrawnLayer(Layer* layer)
{
    auto* native = static_cast<NativeLayerBase*>(layer->getNativeLayer());
    return native != nullptr && !native->hidden;
}

bool hasDrawnLayers(const View& view)
{
    return std::ranges::any_of(view.getLayers(), isDrawnLayer);
}

bool hasVisibleSubviews(const View& view)
{
    return std::ranges::any_of(view.getSubviews(),
                               [](const View* child) { return child->isVisible(); });
}

void compositeLayers(ID2D1DeviceContext* dc,
                     View& view,
                     const D2D1::Matrix3x2F& transform,
                     float scale)
{
    for (auto* layer: view.getLayers())
    {
        if (!isDrawnLayer(layer))
            continue;

        auto* native = static_cast<NativeLayerBase*>(layer->getNativeLayer());
        auto layerTransform =
            D2D1::Matrix3x2F::Translation(native->position.x, native->position.y)
            * transform;

        auto faded = native->opacity < 1.0f;
        if (faded)
            pushOpacityLayer(dc, layerTransform, native->opacity);

        native->drawInto(dc, layerTransform, scale);

        if (faded)
            dc->PopLayer();
    }
}

void compositeSubviews(ID2D1DeviceContext* dc,
                       View& view,
                       const D2D1::Matrix3x2F& transform,
                       float scale)
{
    for (auto* child: view.getSubviews())
    {
        if (!child->isVisible())
            continue;

        auto bounds = child->getBounds();
        auto childTransform =
            D2D1::Matrix3x2F::Translation(bounds.x, bounds.y) * transform;

        dc->SetTransform(childTransform);
        dc->PushAxisAlignedClip(D2D1::RectF(0, 0, bounds.w, bounds.h),
                                D2D1_ANTIALIAS_MODE_ALIASED);
        compositeView(dc, *child, childTransform, scale);
        dc->PopAxisAlignedClip();
    }
}

void compositeView(ID2D1DeviceContext* dc,
                   View& view,
                   const D2D1::Matrix3x2F& transform,
                   float scale)
{
    auto grouped = view.getOpacity() < 1.0f;
    if (grouped)
        pushOpacityLayer(dc, transform, view.getOpacity());

    {
        auto painter = D2DContext(dc, transform);
        view.paint(painter);
        painter.finish();
    }

    compositeLayers(dc, view, transform, scale);

    drawImageIntoContext(
        dc, view.renderNativeContent(scale), view.getLocalBounds(), transform, 1.0f);

    compositeSubviews(dc, view, transform, scale);

    if (grouped)
        dc->PopLayer();
}

Image readbackComposite(OffscreenComposite& composite)
{
    if (!composite.valid())
        return {};

    auto hr = composite.dc->EndDraw();

    if (auto injected =
            Detail::takeInjectedDeviceFault(Detail::DeviceFault::SnapshotEndDraw);
        FAILED(injected))
        hr = injected;

    if (FAILED(hr))
    {
        handleDeviceLossIfNeeded(hr);
        return {};
    }

    auto properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED));

    auto size = D2D1::SizeU(static_cast<UINT>(composite.pixelWidth),
                            static_cast<UINT>(composite.pixelHeight));

    ComPtr<ID2D1Bitmap1> readable;
    if (FAILED(composite.dc->CreateBitmap(
            size, nullptr, 0, &properties, readable.GetAddressOf())))
        return {};

    auto dstPoint = D2D1::Point2U(0, 0);
    auto srcRect = D2D1::RectU(0,
                               0,
                               static_cast<UINT>(composite.pixelWidth),
                               static_cast<UINT>(composite.pixelHeight));

    if (FAILED(
            readable->CopyFromBitmap(&dstPoint, composite.target.Get(), &srcRect)))
        return {};

    D2D1_MAPPED_RECT mapped = {};
    if (FAILED(readable->Map(D2D1_MAP_OPTIONS_READ, &mapped)))
        return {};

    auto image = imageFromPremultipliedBgra(
        mapped.bits, composite.pixelWidth, composite.pixelHeight, mapped.pitch);

    readable->Unmap();
    return image;
}

struct AsyncTarget
{
    View* view = nullptr;
    Point offset;
    float opacity = 1.0f;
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
    OffscreenComposite composite;
    Threads::AsyncPromise<Image> promise;
    int remaining = 0;
};
} // namespace

Image View::renderToImage(float scale)
{
    auto resolvedScale = scale > 0.0f ? scale : impl->hostDpiScale();

    auto surface = LazySnapshotSurface(getLocalBounds(), resolvedScale);
    auto transform = surface.transform();
    auto& composite = surface.composite;

    if (getOpacity() < 1.0f || !surface.isWholePixels())
    {
        if (!surface.open())
            return {};

        compositeView(composite.dc.Get(), *this, transform, resolvedScale);
        return readbackComposite(composite);
    }

    {
        auto painter = D2DContext(surface, true);
        paint(painter);
    }

    if (hasDrawnLayers(*this) && surface.open())
        compositeLayers(composite.dc.Get(), *this, transform, resolvedScale);

    if (surface.failedToOpen())
        return {};

    auto native = renderNativeContent(resolvedScale);

    if (!surface.hasSurface() && surface.isCoveredBy(native)
        && !hasVisibleSubviews(*this))
        return native;

    if (!surface.open())
        return {};

    drawImageIntoContext(
        composite.dc.Get(), native, getLocalBounds(), transform, 1.0f);
    compositeSubviews(composite.dc.Get(), *this, transform, resolvedScale);

    return readbackComposite(composite);
}

Threads::Async<Image> View::renderToImageAsync(float scale)
{
    auto resolvedScale = scale > 0.0f ? scale : impl->hostDpiScale();

    auto state = std::make_shared<AsyncComposite>();
    auto result = state->promise.get();

    state->composite = makeOffscreenComposite(getLocalBounds(), resolvedScale);
    if (!state->composite.valid())
    {
        state->promise.resolve({});
        return result;
    }

    auto rootTransform = D2D1::Matrix3x2F::Scale(resolvedScale, resolvedScale);
    compositeView(state->composite.dc.Get(), *this, rootTransform, resolvedScale);

    auto targets = Vector<AsyncTarget> {};
    collectAsyncContent(*this, {0.f, 0.f}, 1.0f, targets);

    if (targets.empty())
    {
        state->promise.resolve(readbackComposite(state->composite));
        return result;
    }

    state->remaining = targets.size();

    for (auto& target: targets)
    {
        auto* webView = target.view;
        auto dest = Rect {target.offset.x,
                          target.offset.y,
                          webView->getBounds().w,
                          webView->getBounds().h};
        auto webOpacity = target.opacity;

        webView->captureAsyncContent(
            resolvedScale,
            [state, dest, webOpacity, rootTransform](const Image& webImage)
            {
                drawImageIntoContext(state->composite.dc.Get(),
                                     webImage,
                                     dest,
                                     rootTransform,
                                     webOpacity);

                if (--state->remaining == 0)
                    state->promise.resolve(readbackComposite(state->composite));
            });
    }

    return result;
}

void View::viewAdded(View& view)
{
    impl->addSubview(view);
}

void View::viewRemoved(View& view)
{
    impl->removeSubview(view);
}
} // namespace eacp::Graphics
