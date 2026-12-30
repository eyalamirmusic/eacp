#include "Layer.h"

#include "../Component/Component.h"
#include "../Graphics/CanvasPainter.h"

#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/Device/Device.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace eacp::UI
{
namespace
{
constexpr int maxLayerSize = 4096;
constexpr int maxFrameLayerSize = 8192;

constexpr auto colorFormat = GPU::TextureFormat::BGRA8Unorm;

int devicePixels(float points, float scale, float phase)
{
    constexpr auto largestCounted =
        (float) (1 << std::numeric_limits<float>::digits);

    auto isPlaced = std::isfinite(scale) && std::isfinite(phase);
    auto pixels = std::ceil(phase + points * scale - 0.001f);

    if (!isPlaced || std::isnan(pixels))
        return 0;

    return (int) std::clamp(pixels, 0.f, largestCounted);
}

float fractionOf(float pixels)
{
    return pixels - std::floor(pixels);
}
} // namespace

Layer::Layer(Component& ownerToUse)
    : owner(ownerToUse)
{
    owner.addLayer(*this);
}

Layer::~Layer()
{
    owner.removeLayer(*this);

    for (auto* painter: drawnBy)
        painter->drawnLayerDeleted(*this);

    if (content != nullptr)
        content->capturingLayer = nullptr;

    owner.repaint();
}

void Layer::setBounds(const Rect& newBounds)
{
    if (sameRect(bounds, newBounds))
        return;

    bounds = newBounds;
    setDirty();
}

void Layer::setOpacity(float newOpacity)
{
    auto previous = std::exchange(opacity, std::clamp(newOpacity, 0.f, 1.f));

    if (opacity != previous)
        repaintCanvases();

    owner.invalidateHost();
}

void Layer::setTransform(const GPUWidgets::AffineTransform& newTransform)
{
    auto previous = std::exchange(transform, newTransform);

    if (transform != previous)
        repaintCanvases();

    owner.invalidateHost();
}

void Layer::setContent(Component* subtreeRoot)
{
    if (subtreeRoot == &owner)
        subtreeRoot = nullptr;

    if (content == subtreeRoot)
        return;

    if (content != nullptr)
        content->capturingLayer = nullptr;

    if (subtreeRoot != nullptr && subtreeRoot->capturingLayer != nullptr)
        subtreeRoot->capturingLayer->setContent(nullptr);

    content = subtreeRoot;

    if (content != nullptr)
        content->capturingLayer = this;

    setDirty();
}

Component* Layer::getContent() const
{
    return content;
}

void Layer::setDepth(bool shouldHaveDepth)
{
    if (depth == shouldHaveDepth)
        return;

    depth = shouldHaveDepth;
    setDirty();
}

bool Layer::hasDepth() const
{
    return depth;
}

void Layer::setStencil(bool shouldHaveStencil)
{
    if (stencil == shouldHaveStencil)
        return;

    stencil = shouldHaveStencil;
    setDirty();
}

bool Layer::hasStencil() const
{
    return stencil;
}

void Layer::setSampleCount(int newSampleCount)
{
    newSampleCount = std::max(1, newSampleCount);

    if (sampleCount == newSampleCount)
        return;

    sampleCount = newSampleCount;
    setDirty();
}

int Layer::getSampleCount() const
{
    return sampleCount;
}

GPU::PixelFormat Layer::getColorFormat() const
{
    return GPU::pixelFormatFor(colorFormat);
}

void Layer::contentChanged()
{
    dirty = true;
}

void Layer::repaintCanvases()
{
    for (auto* painter: drawnBy)
        painter->drawnLayerChanged();
}

void Layer::stopShowing()
{
    if (std::exchange(ready, false))
        repaintCanvases();
}

void Layer::syncFrameBounds(const Rect& newBounds)
{
    if (sameRect(bounds, newBounds))
        return;

    bounds = newBounds;
    dirty = true;
    stopShowing();

    if (!owner.selfDirty)
    {
        owner.selfDirty = true;
        owner.markAncestorsDirty();
    }
}

bool Layer::rendersOwnPass() const
{
    return frameComponent != nullptr || static_cast<bool>(onRender);
}

bool Layer::rendersFrame() const
{
    return frameComponent != nullptr;
}

bool Layer::wantsDepth() const
{
    return rendersOwnPass() && (depth || stencil);
}

bool Layer::wantsStencil() const
{
    return rendersOwnPass() && stencil;
}

int Layer::wantedSampleCount() const
{
    return rendersOwnPass() ? sampleCount : 1;
}

void Layer::setDirty()
{
    dirty = true;
    stopShowing();
    owner.repaint();
}

Rect Layer::getContentUV() const
{
    if (texture == nullptr || contentWidth <= 0 || contentHeight <= 0)
        return {};

    auto width = (float) texture->width();
    auto height = (float) texture->height();

    return {0.f, 0.f, (float) contentWidth / width, (float) contentHeight / height};
}

bool Layer::ensureTexture(float scale, Point phase)
{
    auto width = devicePixels(bounds.w, scale, phase.x);
    auto height = devicePixels(bounds.h, scale, phase.y);
    auto largest = rendersFrame() ? maxFrameLayerSize : maxLayerSize;

    if (width <= 0 || height <= 0)
    {
        stopShowing();
        return false;
    }

    if (width > largest || height > largest)
    {
        reportTooLarge(width, height);
        texture.reset();
        stopShowing();
        return false;
    }

    contentWidth = width;
    contentHeight = height;
    renderedScale = scale;
    renderedPhase = phase;

    auto fits = rendersFrame() ? texture != nullptr && texture->width() == width
                                     && texture->height() == height
                               : texture != nullptr && texture->width() >= width
                                     && texture->height() >= height;

    if (fits && texture->hasDepth() == wantsDepth()
        && texture->hasStencil() == wantsStencil()
        && texture->sampleCount() == wantedSampleCount())
        return true;

    auto descriptor = GPU::TextureDescriptor {};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = colorFormat;
    descriptor.renderTarget = true;
    descriptor.depth = wantsDepth();
    descriptor.stencil = wantsStencil();
    descriptor.sampleCount = wantedSampleCount();

    texture =
        std::make_shared<GPU::Texture>(GPU::Device::shared(), descriptor, nullptr);

    if (!texture->isValid())
    {
        texture.reset();
        stopShowing();
        reportTooLarge(width, height);
        return false;
    }

    reportedTooLarge = false;
    return true;
}

void Layer::reportTooLarge(int width, int height)
{
    if (reportedTooLarge)
        return;

    reportedTooLarge = true;
    LOG("eacp: a layer of ",
        width,
        "x",
        height,
        " pixels could not be given a texture and draws nothing");
}

void Layer::markRendered()
{
    dirty = false;
    ready = true;
    repaintCanvases();
}

Rect Layer::getBounds() const
{
    return bounds;
}

float Layer::getOpacity() const
{
    return opacity;
}

const GPUWidgets::AffineTransform& Layer::getTransform() const
{
    return transform;
}

bool Layer::isEmpty() const
{
    return !ready;
}

const GPU::Texture& Layer::getTexture() const
{
    return *texture;
}

bool Layer::needsRendering(float scale, Point phase) const
{
    return dirty || scale != renderedScale || phase.x != renderedPhase.x
           || phase.y != renderedPhase.y;
}

bool Layer::holdsGlyphsOfOtherEngine(Text::GlyphEngine engine) const
{
    return ready && !rendersOwnPass() && engine != renderedGlyphEngine;
}

Point Layer::pixelPhaseOf(Point position, float scale)
{
    return {fractionOf(position.x * scale), fractionOf(position.y * scale)};
}

Rect Layer::placeOnPixels(const Rect& destination, float pixelScale) const
{
    if (renderedScale <= 0.f || pixelScale <= 0.f)
        return destination;

    auto contentBounds = getContentBounds();

    if (isResampled())
        return {destination.x + contentBounds.x,
                destination.y + contentBounds.y,
                contentBounds.w,
                contentBounds.h};

    auto left = std::round(destination.x * pixelScale - renderedPhase.x);
    auto top = std::round(destination.y * pixelScale - renderedPhase.y);

    return {left / pixelScale, top / pixelScale, contentBounds.w, contentBounds.h};
}

Rect Layer::getContentBounds() const
{
    return {-renderedPhase.x / renderedScale,
            -renderedPhase.y / renderedScale,
            (float) contentWidth / renderedScale,
            (float) contentHeight / renderedScale};
}

Layer::Placement Layer::getPlacement(const Rect& destination, float pixelScale) const
{
    auto placed = placeOnPixels(destination, pixelScale);
    auto inset = Point {destination.x - placed.x, destination.y - placed.y};

    return {placed, transform.about(inset)};
}

bool Layer::isResampled() const
{
    return transform.a != 1.f || transform.b != 0.f || transform.c != 0.f
           || transform.d != 1.f;
}

Rect Layer::getContentArea() const
{
    return {0.f, 0.f, (float) contentWidth, (float) contentHeight};
}
} // namespace eacp::UI
