#pragma once

#include "../DComp-Windows.h"

#include "../Primitives/Primitives.h"

namespace eacp::Graphics
{

struct NativeLayerBase
{
    virtual ~NativeLayerBase() = default;

    void setBounds(const Rect& boundsToUse);
    void setPosition(const Point& pos);
    void setHidden(bool hiddenState);
    void setOpacity(float op);

    void attachTo(IDCompositionVisual2* parent);
    void detach();

    static float systemDpiScale();

    constexpr float getDpiScale() const { return dpiScale; }

    // Call before each render pass; a change recreates the surface.
    void setDpiScale(float scale);

    virtual void createSurface();

    virtual void renderContent() = 0;

    // The transform maps points to device pixels; the float is the scale baked
    // into it.
    virtual void drawInto(ID2D1DeviceContext*, const D2D1::Matrix3x2F&, float);

    void updateVisualPosition();
    void updateVisualOpacity();
    void updateVisualVisibility();

    void ensureContent();

    constexpr void markContentDirty() { contentDirty = true; }

    bool ensureVisual();

    void applyOpacity(float value);

    void applyContentScale();

    Rect bounds;
    Point position;
    float opacity = 1.0f;
    float dpiScale = systemDpiScale();
    bool hidden = false;

    ComPtr<IDCompositionVisual2> visual;
    ComPtr<IDCompositionVisual3> visual3;
    ComPtr<IDCompositionSurface> surface;
    ComPtr<IDCompositionVisual2> parentVisual;
    uint64_t generation = 0;

    bool contentDirty = true;
    bool surfaceDirty = true;
    bool positionDirty = true;
    bool opacityDirty = true;
    bool visibilityDirty = false;
};

} // namespace eacp::Graphics
