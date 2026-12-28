#include "Layer.h"

#include "../Component/Component.h"
#include "../Host/ComponentHost.h"

#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/Device/Device.h>

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
namespace
{
constexpr int maxLayerSize = 4096;
constexpr int maxFrameLayerSize = 8192;

constexpr auto colorFormat = GPU::TextureFormat::BGRA8Unorm;

int devicePixels(float points, float scale, float phase)
{
    return (int) std::ceil(phase + points * scale - 0.001f);
}

float fractionOf(float pixels)
{
    return pixels - std::floor(pixels);
}

constexpr float pixelSnapMargin = 2.f;

Rect grown(const Rect& rect, float margin)
{
    return {rect.x - margin,
            rect.y - margin,
            rect.w + margin * 2.f,
            rect.h + margin * 2.f};
}

Rect extentOf(const Rect& drawn,
              const GPUWidgets::AffineTransform& transform,
              Point ownerOrigin)
{
    auto turned = grown(
        transform.apply(grown({0.f, 0.f, drawn.w, drawn.h}, pixelSnapMargin)),
        pixelSnapMargin);

    return {ownerOrigin.x + drawn.x + turned.x,
            ownerOrigin.y + drawn.y + turned.y,
            turned.w,
            turned.h};
}

bool mayTouch(const Rect& extent, const Rect& surface)
{
    auto isFinite = std::isfinite(extent.x) && std::isfinite(extent.y)
                    && std::isfinite(extent.w) && std::isfinite(extent.h);

    return !isFinite
           || (extent.x < surface.w && extent.right() > 0.f && extent.y < surface.h
               && extent.bottom() > 0.f);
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
    opacity = std::clamp(newOpacity, 0.f, 1.f);
    placementChanged(mayShowInHost());
}

void Layer::setTransform(const GPUWidgets::AffineTransform& newTransform)
{
    auto mayHaveShown = mayShowInHost();

    transform = newTransform;
    placementChanged(mayHaveShown || mayShowInHost());
}

void Layer::placementChanged(bool mayShow)
{
    if (mayShow)
        owner.invalidateHost();
    else
        owner.markCapturingLayersStale();
}

bool Layer::mayShowInHost() const
{
    const auto* host = owner.findHost();

    if (host == nullptr || usedElsewhere)
        return true;

    auto origin = Point {};

    for (const auto* current = &owner; current != nullptr; current = current->parent)
    {
        if (current->capturingLayer != nullptr)
            return current->capturingLayer->mayShowInHost();

        origin.x += current->bounds.x;
        origin.y += current->bounds.y;
    }

    auto surface = host->getLocalBounds();
    auto isDrawnByOwner = false;

    for (const auto* list: {&owner.paintList, &owner.overList})
    {
        for (const auto& drawn: list->getLayers())
        {
            if (drawn.layer != this)
                continue;

            isDrawnByOwner = true;

            if (mayTouch(extentOf(drawn.bounds, transform, origin), surface))
                return true;
        }
    }

    return !isDrawnByOwner;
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

void Layer::syncFrameBounds(const Rect& newBounds)
{
    if (sameRect(bounds, newBounds))
        return;

    bounds = newBounds;
    dirty = true;
    ready = false;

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
    ready = false;
    owner.repaint();
}

Rect Layer::getContentUV() const
{
    if (!texture.has_value() || contentWidth <= 0 || contentHeight <= 0)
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
        return false;

    if (width > largest || height > largest)
    {
        reportTooLarge(width, height);
        texture.reset();
        ready = false;
        return false;
    }

    contentWidth = width;
    contentHeight = height;
    renderedScale = scale;
    renderedPhase = phase;

    auto fits = rendersFrame() ? texture.has_value() && texture->width() == width
                                     && texture->height() == height
                               : texture.has_value() && texture->width() >= width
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

    texture.emplace(GPU::Device::shared(), descriptor, nullptr);

    if (!texture->isValid())
    {
        texture.reset();
        ready = false;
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
    usedElsewhere = true;
    return *texture;
}

bool Layer::needsRendering(float scale, Point phase) const
{
    return dirty || scale != renderedScale || phase.x != renderedPhase.x
           || phase.y != renderedPhase.y;
}

Point Layer::pixelPhaseOf(Point position, float scale)
{
    return {fractionOf(position.x * scale), fractionOf(position.y * scale)};
}

Rect Layer::placeOnPixels(const Rect& destination, float pixelScale) const
{
    if (renderedScale <= 0.f || pixelScale <= 0.f)
        return destination;

    auto width = (float) contentWidth / renderedScale;
    auto height = (float) contentHeight / renderedScale;

    if (isResampled())
        return {destination.x - renderedPhase.x / renderedScale,
                destination.y - renderedPhase.y / renderedScale,
                width,
                height};

    auto left = std::round(destination.x * pixelScale - renderedPhase.x);
    auto top = std::round(destination.y * pixelScale - renderedPhase.y);

    return {left / pixelScale, top / pixelScale, width, height};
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
