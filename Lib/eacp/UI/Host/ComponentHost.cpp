#include "ComponentHost.h"

#include "../Component/GPUComponent.h"
#include "../Widgets/TouchScroller.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/GPU/Frame/Frame.h>

#include <algorithm>
#include <ranges>
#include <utility>

namespace eacp::UI
{
namespace
{
constexpr auto maximumPathPasses = 9;

constexpr auto mostPathBatchBytesWithoutContent = std::int64_t {1} << 20;

void releaseIfLarge(std::optional<GPUWidgets::CoverageBatch>& batch)
{
    if (batch->getReservedBytes() > mostPathBatchBytesWithoutContent)
        batch.emplace();
}

// In points.
constexpr auto unclippedReach = 1.0e6f;

Rect everywhere()
{
    return {-unclippedReach,
            -unclippedReach,
            unclippedReach * 2.f,
            unclippedReach * 2.f};
}

FileDropTarget* asInterestedFileDropTarget(Component& component,
                                           const Vector<std::string>& files)
{
    auto* target = dynamic_cast<FileDropTarget*>(&component);
    return target != nullptr && target->isInterestedInFileDrop(files) ? target
                                                                      : nullptr;
}

Component* visibleChildAt(Component& parent, Point& localPoint)
{
    for (auto* child: std::ranges::reverse_view(parent.getChildren()))
    {
        auto bounds = child->getBounds();
        auto childPoint = Point {localPoint.x - bounds.x, localPoint.y - bounds.y};

        if (child->isVisible() && child->hitTest(childPoint))
        {
            localPoint = childPoint;
            return child;
        }
    }

    return nullptr;
}

bool isWithin(const Component* component, const Component& subtree)
{
    for (; component != nullptr; component = component->getParentComponent())
        if (component == &subtree)
            return true;

    return false;
}
} // namespace

ComponentHost::ComponentHost()
{
    setSampleCount(1);
    setHandlesMouseEvents(true);
    setGrabsFocusOnMouseDown(true);

    setAcceptsFileDrops(true);

    gestures.allowsRecognition = [this](Gesture& gesture)
    { return allowsGesture(gesture); };
    gestures.recognised = [this](Gesture& gesture) { gestureRecognised(gesture); };
}

ComponentHost::~ComponentHost()
{
    if (root != nullptr)
    {
        focusedComponent = nullptr;
        markGPUComponentsHidden(*root);
        root->host = nullptr;
    }
}

void ComponentHost::componentDeleted(Component& component)
{
    subtreeDetached(component);

    if (root == &component)
    {
        root = nullptr;
        lastComponentCount = 0;
        lastPaintedComponents = 0;
        lastDroppedPaths = 0;
        lastMeshedPaths = 0;
        lastSharedMasks = 0;
        lastImageDraws = 0;
    }
}

void ComponentHost::subtreeDetached(Component& subtree)
{
    if (isWithin(hoveredComponent, subtree))
    {
        hoveredComponent->mouseOver = false;
        hoveredComponent = nullptr;
    }

    if (isWithin(fileDragTarget, subtree))
        fileDragTarget = nullptr;

    if (isWithin(mouseDownTarget, subtree))
    {
        mouseDownTarget = nullptr;
        touch = {};
    }

    if (isWithin(focusedComponent, subtree))
    {
        focusedComponent = nullptr;
        hideEditMenu();
    }

    forgetAnimationsIn(subtree);
    markGPUComponentsHidden(subtree);

    gestures.forgetWithin(subtree);

    if (magnifyingGesture != nullptr
        && isWithin(&magnifyingGesture->getComponent(), subtree))
        magnifyingGesture = nullptr;
}

void ComponentHost::setRootComponent(Component& newRoot)
{
    if (root == &newRoot)
        forgetAnimationsIn(*root);
    else if (root != nullptr)
        subtreeDetached(*root);

    if (root != nullptr)
        root->host = nullptr;

    root = &newRoot;
    root->host = this;
    root->setBounds(getRootBounds());

    subtreeAttached(*root);

    repaint();
}

void ComponentHost::forgetContent()
{
    if (auto* leaving = root)
    {
        componentDeleted(*leaving);
        leaving->host = nullptr;
    }

    if (paths.has_value())
    {
        paths.emplace();
        paths->setQuietWalksToShrink(atlasQuietWalks);
    }

    if (ramps.has_value() && ramps->getRowCount() > 0)
        ramps.emplace();

    if (text.has_value() && text->hasBeenUsed())
        text.reset();

    masks.clear();
    imageCache.clear();
    releaseIfLarge(pathBatch);
    releaseIfLarge(paintPathBatch);

    lastPathScale = 0.f;
    lastRecordScale = 0.f;
    pathsSetWhilePainting = false;
}

Rect ComponentHost::getRootBounds() const
{
    auto bounds = getLocalBounds();

    if (!respectsSafeArea)
        return bounds;

    auto inset = bounds.inset(getSafeAreaInsets());

    return {inset.x, inset.y, std::max(0.f, inset.w), std::max(0.f, inset.h)};
}

void ComponentHost::setRespectsSafeArea(bool shouldRespect)
{
    if (respectsSafeArea == shouldRespect)
        return;

    respectsSafeArea = shouldRespect;
    safeAreaInsetsChanged();
}

bool ComponentHost::getRespectsSafeArea() const
{
    return respectsSafeArea;
}

void ComponentHost::safeAreaInsetsChanged()
{
    if (root == nullptr)
        return;

    root->setBounds(getRootBounds());
    updateEditMenuPosition();
    repaint();
}

eacp::Graphics::MouseEvent
    ComponentHost::inRootSpace(const eacp::Graphics::MouseEvent& event) const
{
    if (root == nullptr)
        return event;

    auto origin = Point {root->getBounds().x, root->getBounds().y};
    auto result = event;

    result.pos = event.pos - origin;
    result.downPos = event.downPos - origin;

    return result;
}

void ComponentHost::startAnimating(Component& component)
{
    if (!animating.addIfNotThere(&component))
        return;

    startAnimationClock();
}

void ComponentHost::stopAnimating(Component& component)
{
    for (auto*& entry: animating)
        if (entry == &component)
            entry = nullptr;

    if (!advancingAnimations)
        animating.removeAllMatches(static_cast<Component*>(nullptr));

    retireAnimationClockWhenIdle();
}

bool ComponentHost::isAnimating(const Component& component) const
{
    return animating.contains(&component);
}

void ComponentHost::forgetAnimationsIn(Component& subtree)
{
    for (auto*& entry: animating)
        if (isWithin(entry, subtree))
            entry = nullptr;

    if (!advancingAnimations)
        animating.removeAllMatches(static_cast<Component*>(nullptr));

    retireAnimationClockWhenIdle();
}

void ComponentHost::subtreeAttached(Component& subtree)
{
    if (!subtree.getGestures().empty())
        gestureAdded();

    for (auto* layer: subtree.getLayers())
        if (layer->frameComponent != nullptr)
            layer->frameComponent->resumeIfContinuous();

    for (auto* child: subtree.getChildren())
        subtreeAttached(*child);
}

void ComponentHost::advanceAnimations(double seconds)
{
    if (gestures.isWaitingForTime())
    {
        gestureTime += seconds;
        gestures.advanceTime(gestureTime);
    }

    advancingAnimations = true;

    // By index, since a component may start another as it advances.
    for (auto index = 0; index < animating.size(); ++index)
    {
        auto* component = animating[index];

        if (component != nullptr && !component->advanceAnimation(seconds))
            animating[index] = nullptr;
    }

    advancingAnimations = false;
    animating.removeAllMatches(static_cast<Component*>(nullptr));

    retireAnimationClockWhenIdle();
}

bool ComponentHost::isAnimating() const
{
    return !animating.empty();
}

void ComponentHost::setAnimationClockEnabled(bool shouldRun)
{
    animationClockEnabled = shouldRun;

    if (!shouldRun)
        animationClock.reset();
    else if (needsAnimationClock())
        startAnimationClock();
}

bool ComponentHost::needsAnimationClock() const
{
    return !animating.empty() || gestures.isWaitingForTime();
}

void ComponentHost::setAnimationMaxFps(int fps)
{
    animationMaxFps = std::max(0, fps);

    if (animationClock != nullptr)
        animationClock->setMaxFps(animationMaxFps);
}

int ComponentHost::getAnimationMaxFps() const
{
    return animationMaxFps;
}

void ComponentHost::startAnimationClock()
{
    if (!animationClockEnabled || animationClock != nullptr)
        return;

    auto tick = [this](Threads::FrameTime frame) { advanceAnimations(frame.delta); };
    animationClock.create(Threads::DisplayLink::FrameCallback {tick});
    animationClock->setMaxFps(animationMaxFps);
}

void ComponentHost::retireAnimationClockWhenIdle()
{
    if (needsAnimationClock() || animationClock == nullptr || animationClockRetiring)
        return;

    animationClockRetiring = true;

    async.call(
        [this]
        {
            animationClockRetiring = false;

            if (!needsAnimationClock())
                animationClock.reset();
        });
}

float ComponentHost::getAtlasFillFraction() const
{
    return paths.has_value() ? paths->getFillFraction() : 0.f;
}

int ComponentHost::getAtlasSize() const
{
    return paths.has_value() ? paths->getWidth() : 0;
}

void ComponentHost::setAtlasQuietWalksToShrink(int walks)
{
    atlasQuietWalks = walks;

    if (paths.has_value())
        paths->setQuietWalksToShrink(walks);
}

void ComponentHost::setBackgroundColour(const Color& colour)
{
    background = colour;
    repaint();
}

void ComponentHost::setFont(const Font& fontToUse)
{
    font = fontToUse;

    if (text.has_value())
        text->setFont(font);

    if (root != nullptr)
    {
        markTreeDirty(*root);
        notifyFontChanged(*root);
    }

    repaint();
}

void ComponentHost::notifyFontChanged(Component& component)
{
    component.hostFontChanged();

    const auto& children = component.getChildren();

    for (auto index = 0; index < children.size(); ++index)
        notifyFontChanged(*children[index]);
}

GradientRamps& ComponentHost::gradientRamps() const
{
    if (!ramps.has_value())
        ramps.emplace();

    return *ramps;
}

Text::TextRenderer& ComponentHost::renderer() const
{
    if (!text.has_value())
    {
        text.emplace(font.pointSize, font.family);
        text->setFont(font);
    }

    return *text;
}

float ComponentHost::measureText(std::string_view textToMeasure,
                                 const Font& fontToUse) const
{
    return renderer().measure(textToMeasure, fontToUse);
}

Text::MeasuredText
    ComponentHost::measureTextWithFaces(std::string_view textToMeasure,
                                        const Font& fontToUse) const
{
    return renderer().measureWithFaces(textToMeasure, fontToUse);
}

float ComponentHost::getLineHeight(const Font& fontToUse) const
{
    return renderer().lineHeight(fontToUse);
}

float ComponentHost::getAscent(const Font& fontToUse) const
{
    return renderer().ascent(fontToUse);
}

float ComponentHost::getDescent(const Font& fontToUse) const
{
    return renderer().descent(fontToUse);
}

FontMetrics ComponentHost::getFontMetrics(const Font& fontToUse) const
{
    return renderer().metrics(fontToUse);
}

void ComponentHost::setFontPointSize(float points)
{
    auto updated = font;
    updated.pointSize = points;

    setFont(updated);
}

void ComponentHost::setFontFamily(const std::string& family)
{
    auto updated = font;
    updated.family = family;

    setFont(updated);
}

void ComponentHost::resized()
{
    auto bounds = getLocalBounds();

    if (bounds.w <= 0.f || bounds.h <= 0.f)
        return;

    if (!shapes.has_value())
    {
        paths.emplace();
        paths->setQuietWalksToShrink(atlasQuietWalks);
        shapes.emplace(*paths,
                       gradientRamps(),
                       Point {bounds.w, bounds.h},
                       backingScale(),
                       sampleCount());
        meshes.emplace(
            *paths, gradientRamps(), Point {bounds.w, bounds.h}, sampleCount());
        images.emplace(*paths, Point {bounds.w, bounds.h}, sampleCount());
        images->setPixelScale(backingScale());
        layers.emplace(Point {bounds.w, bounds.h}, sampleCount());
    }

    if (root != nullptr)
        root->setBounds(getRootBounds());

    updateEditMenuPosition();
}

bool ComponentHost::didPressFindEditMenuOpen() const
{
    return pressFoundEditMenuOpen;
}

void ComponentHost::setSurfaceSize(Point size)
{
    if (!shapes.has_value())
        return;

    shapes->setLogicalSize(size);
    shapes->setPixelScale(backingScale());
    meshes->setLogicalSize(size);
    images->setLogicalSize(size);
    images->setPixelScale(backingScale());
    layers->setLogicalSize(size);
    layers->setPixelScale(backingScale());
}

void ComponentHost::markTreeDirty(Component& component)
{
    component.selfDirty = true;
    component.descendantDirty = true;

    for (auto* child: component.getChildren())
        markTreeDirty(*child);
}

void ComponentHost::record(Component& component)
{
    auto local = component.getLocalBounds();

    if (component.isPaintingUnclipped())
        local = {-unclippedReach,
                 -unclippedReach,
                 unclippedReach * 2.f,
                 unclippedReach * 2.f};

    component.paintList.clear();
    component.overList.clear();

    component.selfDirty = false;
    painting = true;

    {
        auto g = Graphics {component.paintList, gradientRamps(), renderer(), local};
        component.paint(g);
    }

    {
        auto g = Graphics {component.overList, gradientRamps(), renderer(), local};
        component.paintOverChildren(g);
    }

    painting = false;

    markLayersUsedElsewhere(component.paintList, &component);
    markLayersUsedElsewhere(component.overList, &component);

    ++paintedThisWalk;
}

void ComponentHost::markLayersUsedElsewhere(const DrawList& list,
                                            const Component* painter)
{
    for (const auto& drawn: list.getLayers())
        if (&drawn.layer->owner != painter)
            drawn.layer->usedElsewhere = true;
}

void ComponentHost::repaint()
{
    if (frameDriver.has_value())
        (*frameDriver)();
    else
        GPUView::repaint();
}

void ComponentHost::setFrameDriver(Callback onFrameNeeded)
{
    frameDriver = std::move(onFrameNeeded);
}

bool ComponentHost::hasFrameDriver() const
{
    return frameDriver.has_value();
}

void ComponentHost::requestFrame()
{
    ++frameRequests;
    repaint();
}

bool ComponentHost::recordComponent(Component& component)
{
    if (!component.isVisible())
        return component.needsRecording();

    auto paintedBefore = paintedThisWalk;

    if (component.selfDirty)
        record(component);

    auto pending = false;

    if (component.descendantDirty)
        for (auto* child: component.getChildren())
            pending = recordComponent(*child) || pending;

    component.descendantDirty = pending;

    if (component.capturingLayer != nullptr && &component != recordingContent
        && paintedThisWalk != paintedBefore)
    {
        component.capturingLayer->contentChanged();
        repaint();
    }

    return pending || component.selfDirty;
}

int ComponentHost::paintDirtyComponents()
{
    if (root == nullptr)
        return 0;

    recordTree();

    if (pathsSetWhilePainting)
    {
        pathsSetWhilePainting = false;
        markOwnersOfDirtyPaths(*root);
        repaint();
    }

    return paintedThisWalk;
}

void ComponentHost::recordTree()
{
    paintedThisWalk = 0;

    struct Publish
    {
        ~Publish() { host.lastPaintedComponents = host.paintedThisWalk; }
        ComponentHost& host;
    } publish {*this};

    if (root->needsRecording())
        recordDirtyTree();

    imageCache.releaseUnused();
}

void ComponentHost::recordDirtyTree()
{
    auto before = renderer().generation();

    recordComponent(*root);

    if (renderer().generation() == before)
        return;

    markTreeDirty(*root);
    recordComponent(*root);
}

void ComponentHost::playComponent(Component& component,
                                  DrawPlayer& player,
                                  Point origin,
                                  const Rect& clip)
{
    if (component.capturingLayer != nullptr)
        return;

    playSubtree(component, player, origin, clip);
}

void ComponentHost::playSubtree(Component& component,
                                DrawPlayer& player,
                                Point origin,
                                const Rect& clip)
{
    if (!component.isVisible())
        return;

    auto bounds = component.getBounds();
    auto position = Point {origin.x + bounds.x, origin.y + bounds.y};

    auto own = Rect {position.x, position.y, bounds.w, bounds.h};
    auto visibleArea =
        component.isPaintingUnclipped() ? clip : clip.intersection(own);

    if (visibleArea.isEmpty())
        return;

    player.play(component.paintList, position, visibleArea);

    for (auto* child: component.getChildren())
        playComponent(*child, player, position, visibleArea);

    player.play(component.overList, position, visibleArea);
}

void ComponentHost::markAllPathsDirty(Component& component)
{
    for (auto* shape: component.getPathShapes())
        shape->invalidate();

    for (auto* child: component.getChildren())
        markAllPathsDirty(*child);
}

void ComponentHost::rasterizeDirtyPaths(Component& component,
                                        GPUWidgets::CoverageBatch& batch,
                                        PathWalk& walk,
                                        Point parentOrigin)
{
    if (!component.isVisible())
        return;

    auto bounds = component.getBounds();
    auto position = Point {parentOrigin.x + bounds.x, parentOrigin.y + bounds.y};

    if (auto* layer = component.capturingLayer;
        layer != nullptr && layer->isResampled())
    {
        auto inLayer =
            Point {bounds.x - layer->getBounds().x, bounds.y - layer->getBounds().y};
        auto* ancestor = component.getParentComponent();

        for (; ancestor != nullptr && ancestor != &layer->owner;
             ancestor = ancestor->getParentComponent())
        {
            inLayer.x += ancestor->getBounds().x;
            inLayer.y += ancestor->getBounds().y;
        }

        if (ancestor != nullptr)
            position = inLayer;
    }

    auto phase = PathShape::pixelPhaseOf(position, backingScale());

    for (auto* shape: component.getPathShapes())
    {
        if (shape->isDirty() || shape->isAtOtherPhase(phase))
        {
            shape->rasterize(*paths, masks, backingScale(), phase, batch);

            if (paths->takeMovedFlag())
                walk.atlasMoved = true;

            if (!component.selfDirty)
            {
                component.selfDirty = true;
                component.markAncestorsDirty();
            }

            if (walk.deferDrops && shape->wasDropped())
            {
                shape->invalidate();
                ++walk.deferred;
                continue;
            }
        }

        if (shape->wasDropped())
            ++walk.dropped;

        if (shape->isMeshed())
            ++walk.meshed;

        if (shape->isSharingMask())
            ++walk.shared;
    }

    for (auto* child: component.getChildren())
        rasterizeDirtyPaths(*child, batch, walk, position);
}

void ComponentHost::renderLayers(GPU::Frame& frame)
{
    if (root == nullptr || !shapes.has_value())
        return;

    lastRenderedLayers = 0;
    paintedThisWalk = 0;
    renderedGPUComponentsThisWalk = 0;
    culledGPUComponentsThisWalk = 0;
    hiddenGPUComponentsThisWalk = 0;

    auto size = frame.logicalSize();
    renderLayers(*root, frame, {}, {0.f, 0.f, size.x, size.y});

    lastRenderedGPUComponents = renderedGPUComponentsThisWalk;
    lastCulledGPUComponents = culledGPUComponentsThisWalk;
    lastHiddenGPUComponents = hiddenGPUComponentsThisWalk;
}

void ComponentHost::renderLayers(Component& component,
                                 GPU::Frame& frame,
                                 Point origin,
                                 const Rect& clip)
{
    if (!component.isVisible())
    {
        markGPUComponentsHidden(component);
        return;
    }

    auto bounds = component.getBounds();
    auto position = Point {origin.x + bounds.x, origin.y + bounds.y};
    auto own = Rect {position.x, position.y, bounds.w, bounds.h};

    auto reach = component.capturingLayer != nullptr ? everywhere() : clip;

    auto visibleArea =
        component.isPaintingUnclipped() ? reach : reach.intersection(own);

    for (auto* child: component.getChildren())
        renderLayers(*child, frame, position, visibleArea);

    auto visibleLocal = visibleArea.isEmpty() ? Rect {}
                                              : Rect {visibleArea.x - position.x,
                                                      visibleArea.y - position.y,
                                                      visibleArea.w,
                                                      visibleArea.h};

    auto earlierLayerRendered = false;

    for (auto* layer: component.getLayers())
    {
        if (layer->rendersFrame())
        {
            if (renderFrameLayer(*layer, frame, visibleLocal, earlierLayerRendered))
                earlierLayerRendered = true;

            continue;
        }

        if (recordContent(*layer))
            layer->contentChanged();

        if (earlierLayerRendered && layer->rendersOwnPass())
            layer->contentChanged();

        auto phase = layer->rendersOwnPass() || layer->isResampled()
                         ? Point {}
                         : Layer::pixelPhaseOf({position.x + layer->getBounds().x,
                                                position.y + layer->getBounds().y},
                                               backingScale());

        if (layer->needsRendering(backingScale(), phase))
        {
            renderLayer(*layer, frame, phase);
            earlierLayerRendered = true;
        }
    }
}

bool ComponentHost::recordContent(Layer& layer)
{
    auto* content = layer.getContent();

    if (layer.rendersOwnPass() || content == nullptr || !content->isVisible()
        || !content->needsRecording())
        return false;

    recordingContent = content;

    auto paintedBefore = paintedThisWalk;
    auto before = renderer().generation();

    recordComponent(*content);

    if (renderer().generation() != before)
    {
        markTreeDirty(*root);
        recordComponent(*content);
    }

    recordingContent = nullptr;

    return paintedThisWalk != paintedBefore;
}

void ComponentHost::recordLayer(Layer& layer, DrawList& list)
{
    auto bounds = layer.getBounds();
    auto g = Graphics {list, *ramps, renderer(), {0.f, 0.f, bounds.w, bounds.h}};

    g.translate(-bounds.x, -bounds.y);

    layer.onPaint(g);

    markLayersUsedElsewhere(list, nullptr);
}

void ComponentHost::renderLayer(Layer& layer,
                                GPU::Frame& frame,
                                Point devicePixelPhase)
{
    auto bounds = layer.getBounds();

    if (!layer.ensureTexture(backingScale(), devicePixelPhase))
        return;

    if (layer.rendersOwnPass())
    {
        renderOwnPass(layer, frame);
        return;
    }

    auto list = std::optional<DrawList> {};
    auto setBefore = pathsSetWhilePainting;
    pathsSetWhilePainting = false;

    if (layer.getContent() == nullptr)
    {
        auto wasPainting = std::exchange(painting, true);
        recordLayer(layer, list.emplace());
        painting = wasPainting;
    }

    auto setByOnPaint = pathsSetWhilePainting;
    pathsSetWhilePainting = setBefore || setByOnPaint;

    auto descriptor = GPU::RenderPassDescriptor {};
    descriptor.clearColor = Color::black(0.f);

    auto pass = frame.beginPass(*layer.texture, descriptor);

    auto area = layer.getContentArea();
    pass.setViewport(area);

    auto surface = Point {area.w / backingScale(), area.h / backingScale()};
    auto shift = Point {devicePixelPhase.x / backingScale(),
                        devicePixelPhase.y / backingScale()};
    auto contentBounds = Rect {shift.x, shift.y, bounds.w, bounds.h};

    setSurfaceSize(surface);

    shapes->begin(pass);
    meshes->begin(pass);
    images->begin(pass);

    text->setViewport(surface, backingScale());
    text->begin();

    {
        auto player = DrawPlayer {*shapes,
                                  *meshes,
                                  *images,
                                  *layers,
                                  *text,
                                  pass,
                                  {0.f, 0.f, surface.x, surface.y},
                                  backingScale()};

        if (list)
            player.play(*list, shift, contentBounds);
        else
            playContent(layer, player, shift);

        player.flush();
    }

    shapes->end();
    meshes->end();
    images->end();

    setSurfaceSize(frame.logicalSize());

    layer.markRendered();
    ++lastRenderedLayers;

    if (setByOnPaint)
    {
        layer.contentChanged();
        repaint();
    }
}

void ComponentHost::playContent(Layer& layer, DrawPlayer& player, Point shift)
{
    auto& content = *layer.getContent();
    auto bounds = layer.getBounds();
    auto origin = Point {shift.x - bounds.x, shift.y - bounds.y};

    auto* ancestor = content.getParentComponent();

    for (; ancestor != nullptr && ancestor != &layer.owner;
         ancestor = ancestor->getParentComponent())
    {
        if (!ancestor->isVisible())
            return;

        origin.x += ancestor->getBounds().x;
        origin.y += ancestor->getBounds().y;
    }

    if (ancestor == nullptr)
        return;

    playSubtree(content, player, origin, {shift.x, shift.y, bounds.w, bounds.h});
}

void ComponentHost::renderOwnPass(Layer& layer, GPU::Frame& frame)
{
    auto descriptor = GPU::RenderPassDescriptor {};
    descriptor.clearColor = Color::black(0.f);
    descriptor.depthAction = GPU::DepthAction::Clear;

    auto area = layer.getContentArea();

    {
        auto pass = frame.beginPass(*layer.texture, descriptor);
        pass.setViewport(area);

        layer.onRender(pass, area);
    }

    layer.markRendered();
    ++lastRenderedLayers;
}

bool ComponentHost::renderFrameLayer(Layer& layer,
                                     GPU::Frame& frame,
                                     const Rect& visibleLocal,
                                     bool earlierLayerRendered)
{
    auto& component = *layer.frameComponent;

    layer.syncFrameBounds(component.getLocalBounds());

    if (component.selfDirty || earlierLayerRendered)
        layer.contentChanged();

    component.resumeIfContinuous();
    component.setVisibility(visibleLocal);
    component.collectGpuTime();

    if (component.wasCulledLastFrame())
    {
        ++culledGPUComponentsThisWalk;
        return false;
    }

    if (!layer.needsRendering(backingScale())
        || !layer.ensureTexture(backingScale()))
        return false;

    {
        const auto& target = *layer.texture;
        auto redirect = GPU::Frame::Redirect {
            frame, target, backingScale(), component.timingLabel()};
        component.renderFrame(frame, target);
    }

    layer.markRendered();
    ++lastRenderedLayers;
    ++renderedGPUComponentsThisWalk;

    return true;
}

void ComponentHost::markGPUComponentsHidden(Component& component)
{
    for (auto* layer: component.getLayers())
    {
        if (layer->frameComponent != nullptr)
        {
            layer->frameComponent->markHidden();
            layer->frameComponent->collectGpuTime();
            ++hiddenGPUComponentsThisWalk;
        }
    }

    for (auto* child: component.getChildren())
        markGPUComponentsHidden(*child);
}

void ComponentHost::dropLayerTextures(Component& component)
{
    for (auto* layer: component.getLayers())
    {
        layer->texture.reset();
        layer->ready = false;
        layer->dirty = true;
    }

    for (auto* child: component.getChildren())
        dropLayerTextures(*child);
}

void ComponentHost::notifyDeviceRestored(Component& component)
{
    for (auto* layer: component.getLayers())
        if (layer->frameComponent != nullptr)
        {
            layer->frameComponent->renderedTarget.reset();
            layer->frameComponent->onDeviceRestored();
        }

    for (auto* child: component.getChildren())
        notifyDeviceRestored(*child);
}

void ComponentHost::deviceRestored()
{
    shapes.reset();
    meshes.reset();
    images.reset();
    layers.reset();
    paths.reset();
    masks.clear();
    pathBatch.emplace();
    paintPathBatch.emplace();
    text.reset();
    ramps.reset();
    imageCache.clear();

    lastPathScale = 0.f;
    lastRecordScale = 0.f;

    ComponentHost::resized();

    if (root == nullptr)
        return;

    dropLayerTextures(*root);
    markTreeDirty(*root);
    markAllPathsDirty(*root);
    notifyDeviceRestored(*root);

    repaint();
}

void ComponentHost::rasterizePaths(GPU::Frame& frame)
{
    if (root == nullptr || !paths.has_value())
        return;

    masks.setScale(backingScale());

    if (backingScale() != lastPathScale)
    {
        lastPathScale = backingScale();
        markAllPathsDirty(*root);
    }

    auto generationBefore = paths->generation();

    paths->setRelocationAllowed(true);

    if (paths->shrinkToFit())
    {
        markAllPathsDirty(*root);
        masks.clear();
    }

    auto walk = PathWalk {};

    for (auto attempt = 0; attempt < maximumPathPasses; ++attempt)
    {
        auto isLastAttempt = attempt == maximumPathPasses - 1;
        paths->setRelocationAllowed(!isLastAttempt);

        walk = PathWalk {};

        pathBatch->begin(paths->getTexture());
        rasterizeDirtyPaths(*root, *pathBatch, walk);

        if (!walk.atlasMoved)
            break;

        markAllPathsDirty(*root);
        paths->forgetAllocations();
        masks.clear();
    }

    if (!pathBatch->isEmpty())
    {
        auto compute = frame.beginCompute();
        pathBatch->dispatch(compute);
    }

    if (paths->generation() != generationBefore)
        markTreeDirty(*root);

    lastMeshedPaths = walk.meshed;
    lastSharedMasks = walk.shared;

    reportDroppedPaths(walk.dropped);
}

bool ComponentHost::rasterizePathsSetWhilePainting(GPU::Frame& frame)
{
    if (!pathsSetWhilePainting || root == nullptr || !paths.has_value())
        return false;

    pathsSetWhilePainting = false;

    paths->setRelocationAllowed(false);

    auto walk = PathWalk {};
    walk.deferDrops = true;

    paintPathBatch->begin(paths->getTexture());
    rasterizeDirtyPaths(*root, *paintPathBatch, walk);

    if (!paintPathBatch->isEmpty())
    {
        auto compute = frame.beginCompute();
        paintPathBatch->dispatch(compute);
    }

    lastMeshedPaths = walk.meshed;
    lastSharedMasks = walk.shared;

    reportDroppedPaths(walk.dropped);

    if (walk.deferred > 0)
        repaint();

    recordTree();

    if (pathsSetWhilePainting)
    {
        pathsSetWhilePainting = false;
        markOwnersOfDirtyPaths(*root);
        repaint();
    }

    return true;
}

void ComponentHost::markOwnersOfDirtyPaths(Component& component)
{
    if (!component.isVisible())
        return;

    for (auto* shape: component.getPathShapes())
    {
        if (shape->isDirty() && !component.selfDirty)
        {
            component.selfDirty = true;
            component.markAncestorsDirty();
        }
    }

    for (auto* child: component.getChildren())
        markOwnersOfDirtyPaths(*child);
}

void ComponentHost::reportDroppedPaths(int count)
{
    if (count == lastDroppedPaths)
        return;

    lastDroppedPaths = count;
    onPathsDropped(count);
}

void ComponentHost::render(GPU::Frame& frame)
{
    const auto size = frame.logicalSize();
    auto bounds = Rect {0.f, 0.f, size.x, size.y};

    if (root == nullptr || !shapes.has_value() || bounds.w <= 0.f || bounds.h <= 0.f)
    {
        frame.beginPass({background});
        return;
    }

    renderer();

    setSurfaceSize(size);

    text->setViewport({bounds.w, bounds.h}, backingScale());

    lastComponentCount = root->countComponentsInTree();

    if (backingScale() != lastRecordScale)
    {
        lastRecordScale = backingScale();
        markTreeDirty(*root);
    }

    rasterizePaths(frame);
    renderLayers(frame);

    auto paintedForLayers = paintedThisWalk;

    recordTree();

    auto painted = paintedForLayers + lastPaintedComponents;

    if (rasterizePathsSetWhilePainting(frame))
        painted += lastPaintedComponents;

    lastPaintedComponents = painted;

    text->setViewport({bounds.w, bounds.h}, backingScale());
    text->begin();

    auto pass = frame.beginPass({background});
    shapes->begin(pass);
    meshes->begin(pass);
    images->begin(pass);

    auto player = DrawPlayer {
        *shapes, *meshes, *images, *layers, *text, pass, bounds, backingScale()};

    playComponent(*root, player, {}, bounds);

    player.flush();

    lastClipChanges = player.getClipChangeCount();
    lastRendererSwitches = player.getRendererSwitchCount();
    lastImageDraws = images->getDrawCount();
}

MouseEvent ComponentHost::makeEvent(const Component& target,
                                    const eacp::Graphics::MouseEvent& event) const
{
    auto result = MouseEvent {};

    result.position = target.rootPointToLocal(event.pos);
    result.downPosition = target.rootPointToLocal(dragOrigin);
    result.delta = event.delta;
    result.rawDelta = event.rawDelta;
    result.pressure = event.pressure;
    result.scrollPhase = event.scrollPhase;
    result.button = event.button;
    result.modifiers = event.modifiers;
    result.clickCount = event.clickCount;
    result.wheelDelta = event.delta;
    result.preciseWheel = event.preciseScrolling;
    result.magnifyScale = event.magnifyScale;
    result.fromTouch = event.fromTouch;
    result.timestamp = event.timestamp;

    return result;
}

void ComponentHost::setHoveredComponent(Component* component,
                                        const eacp::Graphics::MouseEvent& event)
{
    if (hoveredComponent == component)
        return;

    if (hoveredComponent != nullptr)
    {
        hoveredComponent->mouseOver = false;
        hoveredComponent->mouseExit(makeEvent(*hoveredComponent, event));
    }

    hoveredComponent = component;

    if (hoveredComponent != nullptr)
    {
        hoveredComponent->mouseOver = true;
        hoveredComponent->mouseEnter(makeEvent(*hoveredComponent, event));
    }

    updateMouseCursor();
}

void ComponentHost::updateMouseCursor()
{
    const auto wanted = hoveredComponent != nullptr
                            ? hoveredComponent->getMouseCursor()
                            : eacp::Graphics::MouseCursor {};

    if (getMouseCursor() == wanted)
        return;

    setMouseCursor(wanted);
    onMouseCursorChanged();
}

void ComponentHost::updateHover(Component* target,
                                const eacp::Graphics::MouseEvent& event)
{
    setHoveredComponent(target, event);

    if (target != nullptr)
        target->mouseMove(makeEvent(*target, event));
}

void ComponentHost::setFocusedComponent(Component* component)
{
    if (focusedComponent == component)
        return;

    auto* previous = focusedComponent;

    hideEditMenu();

    // Before the callbacks, so focusLost and focusGained see the new focus.
    focusedComponent = component;

    if (previous != nullptr)
        previous->focusLost();

    if (focusedComponent == nullptr)
    {
        setWantsTextInput(false);
    }
    else
    {
        getProperties().wantsTextInput = focusedComponent->wantsTextInput();
        focus();
        focusedComponent->focusGained();
    }

    repaint();
}

Component* ComponentHost::moveFocusToPressed(Component* pressed)
{
    for (auto* current = pressed; current != nullptr;
         current = current->getParentComponent())
    {
        if (current->getWantsKeyboardFocus())
        {
            setFocusedComponent(current);
            return current;
        }
    }

    return nullptr;
}

void ComponentHost::focusTapped(Component* pressed)
{
    auto* before = focusedComponent;
    auto* focused = moveFocusToPressed(pressed);

    if (focused != nullptr && focused == before && focused->wantsTextInput())
        focus();
}

bool ComponentHost::dispatchKey(const eacp::Graphics::KeyEvent& event, bool isDown)
{
    return offerKeyUpwards(
        focusedComponent != nullptr ? focusedComponent : root, event, isDown);
}

bool ComponentHost::offerKeyUpwards(Component* first,
                                    const eacp::Graphics::KeyEvent& event,
                                    bool isDown)
{
    for (auto* current = first; current != nullptr;
         current = current->getParentComponent())
    {
        if (isDown ? current->keyDown(event) : current->keyUp(event))
            return true;
    }

    return false;
}

bool ComponentHost::moveFocusByTab(const eacp::Graphics::KeyEvent& event)
{
    if (!tabMovesFocus || event.keyCode != eacp::Graphics::KeyCode::Tab)
        return false;

    auto* from = focusedComponent != nullptr ? focusedComponent : root;

    if (from == nullptr)
        return false;

    const auto forwards = !event.modifiers.shift;
    auto* next = from->nextComponentWantingFocus(forwards, tabWraps);

    if (next == nullptr)
        return false;

    moveFocusByTabTo(*next, forwards);

    return true;
}

void ComponentHost::moveFocusByTabTo(Component& component, bool forwards)
{
    setFocusedComponent(&component);

    if (focusedComponent == &component)
        component.focusEnteredByTab(forwards);
}

void ComponentHost::setTabWraps(bool shouldWrap)
{
    tabWraps = shouldWrap;
}

void ComponentHost::focusByTab(bool forwards)
{
    if (root == nullptr)
        return;

    const auto startsAtRoot = forwards && root->getWantsKeyboardFocus();
    auto* entered = startsAtRoot ? root : root->nextComponentWantingFocus(forwards);

    if (entered != nullptr)
        moveFocusByTabTo(*entered, forwards);
}

void ComponentHost::passKeyOnFrom(Component& keptBy,
                                  const eacp::Graphics::KeyEvent& event)
{
    const auto isDown = event.type == eacp::Graphics::KeyEventType::Down;

    if (offerKeyUpwards(keptBy.getParentComponent(), event, isDown)
        || (isDown && moveFocusByTab(event)))
        return;

    passKeyToParents(event);
}

void ComponentHost::keyDown(const eacp::Graphics::KeyEvent& event)
{
    if (root != nullptr && (dispatchKey(event, true) || moveFocusByTab(event)))
        return;

    passKeyOn();
}

void ComponentHost::keyUp(const eacp::Graphics::KeyEvent& event)
{
    if (root == nullptr || !dispatchKey(event, false))
        passKeyOn();
}

Component*
    ComponentHost::findTouchInterceptor(Component* from,
                                        const eacp::Graphics::MouseEvent& event)
{
    for (auto* current = from; current != nullptr;
         current = current->getParentComponent())
    {
        if (current->interceptsTouch(makeEvent(*current, event)))
            return current;
    }

    return nullptr;
}

void ComponentHost::handTouchTo(Component& interceptor,
                                const eacp::Graphics::MouseEvent& event)
{
    if (mouseDownTarget != nullptr)
        mouseDownTarget->mouseCancel(makeEvent(*mouseDownTarget, event));

    touch.settled = true;
    touch.handedOff = true;
    mouseDownTarget = &interceptor;

    gestures.cancelInside(interceptor);
    setHoveredComponent(nullptr, event);

    auto atDown = event;
    atDown.pos = dragOrigin;
    atDown.timestamp = touch.downTime;

    interceptor.mouseDown(makeEvent(interceptor, atDown));
}

void ComponentHost::settleTouchDrag(const eacp::Graphics::MouseEvent& event)
{
    if (!touch.active || touch.settled || mouseDownTarget == nullptr)
        return;

    if (mouseDownTarget->claimsTouchDrag(makeEvent(*mouseDownTarget, event)))
    {
        touch.settled = true;
        return;
    }

    auto* above = mouseDownTarget->getParentComponent();

    if (auto* interceptor = findTouchInterceptor(above, event))
        handTouchTo(*interceptor, event);
}

bool ComponentHost::wasTouchTap(const eacp::Graphics::MouseEvent& event) const
{
    return touch.active && !touch.handedOff
           && isWithinTouchSlop(dragOrigin, event.pos);
}

void ComponentHost::mouseDown(const eacp::Graphics::MouseEvent& hostEvent)
{
    if (root == nullptr)
        return;

    pressFoundEditMenuOpen = wasShowingEditMenuAt(hostEvent.timestamp);
    hideEditMenu();

    auto event = inRootSpace(hostEvent);

    dragOrigin = event.pos;
    lastMousePosition = event.pos;
    pressClickCount = event.clickCount;

    touch = {event.fromTouch, false, event.timestamp};
    lastPressEvent = event;

    mouseDownTarget = root->getComponentAt(event.pos);

    auto* gesturesFromHere = mouseDownTarget;

    if (touch.active)
    {
        if (auto* interceptor = findTouchInterceptor(mouseDownTarget, event))
        {
            touch.settled = true;
            touch.handedOff = true;
            mouseDownTarget = interceptor;
            gesturesFromHere = interceptor;
        }
    }

    if (event.button == eacp::Graphics::MouseButton::Left)
        pressGestures(mousePointerId, event, gesturesFromHere);

    if (mouseDownTarget != nullptr)
    {
        if (!touch.active)
            moveFocusToPressed(mouseDownTarget);

        // Losing focus can delete the pressed component.
        if (mouseDownTarget == nullptr)
            return;

        setHoveredComponent(mouseDownTarget, event);
        mouseDownTarget->mouseDown(makeEvent(*mouseDownTarget, event));
    }
}

void ComponentHost::mouseDragged(const eacp::Graphics::MouseEvent& hostEvent)
{
    auto event = inRootSpace(hostEvent);

    lastMousePosition = event.pos;
    lastPressEvent = event;

    moveGestures(mousePointerId, event);

    settleTouchDrag(event);

    if (mouseDownTarget != nullptr)
        mouseDownTarget->mouseDrag(makeEvent(*mouseDownTarget, event));
}

void ComponentHost::mouseUp(const eacp::Graphics::MouseEvent& hostEvent)
{
    auto event = inRootSpace(hostEvent);

    lastMousePosition = event.pos;

    if (wasTouchTap(event))
        focusTapped(mouseDownTarget);

    if (mouseDownTarget != nullptr)
        mouseDownTarget->mouseUp(makeEvent(*mouseDownTarget, event));

    // The release can delete the pressed component.
    if (mouseDownTarget != nullptr && pressClickCount == 2)
    {
        auto doubleClick = makeEvent(*mouseDownTarget, event);
        doubleClick.clickCount = pressClickCount;
        mouseDownTarget->mouseDoubleClick(doubleClick);
    }

    mouseDownTarget = nullptr;
    pressClickCount = 1;
    touch = {};

    releaseGestures(mousePointerId, event);

    if (root != nullptr)
        setHoveredComponent(root->getComponentAt(event.pos), event);
}

void ComponentHost::mouseMoved(const eacp::Graphics::MouseEvent& hostEvent)
{
    if (root == nullptr)
        return;

    auto event = inRootSpace(hostEvent);

    lastMousePosition = event.pos;
    updateHover(root->getComponentAt(event.pos), event);
}

void ComponentHost::mouseExited(const eacp::Graphics::MouseEvent& hostEvent)
{
    setHoveredComponent(nullptr, inRootSpace(hostEvent));
}

void ComponentHost::cancelMouse()
{
    auto event = lastPressEvent;
    event.pos = lastMousePosition;

    gestures.pointerCancelled(mousePointerId);

    if (auto* pressed = std::exchange(mouseDownTarget, nullptr))
        pressed->mouseCancel(makeEvent(*pressed, event));

    pressClickCount = 1;
    touch = {};

    setHoveredComponent(nullptr, event);
}

void ComponentHost::mouseWheel(const eacp::Graphics::MouseEvent& hostEvent)
{
    if (root == nullptr)
        return;

    hideEditMenu();

    auto event = inRootSpace(hostEvent);

    auto* target = root->getComponentAt(event.pos);

    while (target != nullptr)
    {
        if (target->mouseWheelMove(makeEvent(*target, event)))
            return;

        target = target->getParentComponent();
    }
}

void ComponentHost::mouseMagnify(const eacp::Graphics::MouseEvent& hostEvent)
{
    if (root == nullptr)
        return;

    auto event = inRootSpace(hostEvent);

    using Phase = eacp::Graphics::ScrollPhase;

    if (magnifyingGesture != nullptr && event.scrollPhase != Phase::Began)
    {
        auto* gesture = magnifyingGesture;

        if (event.scrollPhase != Phase::Changed)
            magnifyingGesture = nullptr;

        gesture->trackpadMagnify(
            event.scrollPhase,
            event.magnifyScale,
            gesture->getComponent().rootPointToLocal(event.pos));
        return;
    }

    magnifyingGesture = nullptr;

    auto* target = root->getComponentAt(event.pos);

    while (target != nullptr)
    {
        if (target->mouseMagnify(makeEvent(*target, event)))
            return;

        if (offerMagnifyToGestures(*target, event))
            return;

        target = target->getParentComponent();
    }
}

bool ComponentHost::offerMagnifyToGestures(Component& component,
                                           const eacp::Graphics::MouseEvent& event)
{
    if (event.scrollPhase != eacp::Graphics::ScrollPhase::Began)
        return false;

    auto local = component.rootPointToLocal(event.pos);

    for (auto* gesture: component.getGestures())
    {
        auto* pinch = dynamic_cast<PinchGesture*>(gesture);

        if (pinch != nullptr
            && pinch->trackpadMagnify(event.scrollPhase, event.magnifyScale, local))
        {
            magnifyingGesture = pinch;
            return true;
        }
    }

    return false;
}

void ComponentHost::gestureAdded()
{
    setHandlesTouchEvents(true);
}

void ComponentHost::gestureRemoved(Gesture& gesture)
{
    gestures.forget(gesture);

    if (magnifyingGesture == &gesture)
        magnifyingGesture = nullptr;
}

Vector<Gesture*> ComponentHost::gesturesFrom(Component* pressed)
{
    auto found = Vector<Gesture*> {};

    for (auto* current = pressed; current != nullptr;
         current = current->getParentComponent())
        found.addFrom(current->getGestures());

    return found;
}

GesturePointer ComponentHost::gesturePointer(int id,
                                             Point rootPosition,
                                             double time,
                                             int tapCount)
{
    gestureTime = std::max(gestureTime, time);

    return {.id = id,
            .position = rootPosition,
            .time = gestureTime,
            .tapCount = tapCount};
}

void ComponentHost::pressGestures(int id,
                                  const eacp::Graphics::MouseEvent& event,
                                  Component* hit)
{
    auto candidates = gesturesFrom(hit);

    if (!event.fromTouch)
        candidates.removeIndexesMatching([](const Gesture* gesture)
                                         { return gesture->isTouchOnly(); });

    if (candidates.empty() && !gestures.hasPointers())
        return;

    gestures.pointerDown(
        gesturePointer(id, event.pos, event.timestamp, event.clickCount),
        candidates);

    tickGesturesIfWaiting();
}

void ComponentHost::moveGestures(int id, const eacp::Graphics::MouseEvent& event)
{
    if (!gestures.hasPointer(id))
        return;

    gestures.pointerMoved(gesturePointer(id, event.pos, event.timestamp, 1));
}

void ComponentHost::releaseGestures(int id, const eacp::Graphics::MouseEvent& event)
{
    if (!gestures.hasPointer(id))
        return;

    gestures.pointerUp(gesturePointer(id, event.pos, event.timestamp, 1));
}

void ComponentHost::tickGesturesIfWaiting()
{
    if (gestures.isWaitingForTime())
        startAnimationClock();
}

bool ComponentHost::allowsGesture(Gesture& gesture)
{
    if (!gesture.isFollowing(mousePointerId) || mouseDownTarget == nullptr)
        return true;

    auto& watched = gesture.getComponent();

    if (&watched == mouseDownTarget || !isWithin(mouseDownTarget, watched))
        return true;

    if (touch.settled && !touch.handedOff)
        return false;

    if (mouseDownTarget->claimsTouchDrag(
            makeEvent(*mouseDownTarget, lastPressEvent)))
    {
        touch.settled = true;
        return false;
    }

    return true;
}

void ComponentHost::gestureRecognised(Gesture& gesture)
{
    if (!gesture.isFollowing(mousePointerId) || mouseDownTarget == nullptr)
        return;

    auto* pressed = mouseDownTarget;

    mouseDownTarget = nullptr;
    pressClickCount = 1;
    touch.settled = true;
    touch.handedOff = true;

    setHoveredComponent(nullptr, lastPressEvent);
    pressed->mouseCancel(makeEvent(*pressed, lastPressEvent));
}

eacp::Graphics::MouseEvent
    ComponentHost::touchAsMouse(const eacp::Graphics::TouchEvent& finger,
                                Point previous)
{
    using Phase = eacp::Graphics::TouchPhase;
    using Type = eacp::Graphics::MouseEventType;

    auto mouse = eacp::Graphics::MouseEvent {};

    mouse.pos = finger.pos;
    mouse.downPos = finger.downPos;
    mouse.delta = finger.pos - previous;
    mouse.rawDelta = mouse.delta;
    mouse.button = eacp::Graphics::MouseButton::Left;
    mouse.timestamp = finger.timestamp;
    mouse.fromTouch = true;

    switch (finger.phase)
    {
        case Phase::Began:
            mouse.type = Type::Down;
            break;
        case Phase::Moved:
            mouse.type = Type::Dragged;
            break;
        case Phase::Ended:
        case Phase::Cancelled:
            mouse.type = Type::Up;
            break;
    }

    if (mouse.type != Type::Dragged)
    {
        mouse.pressure = finger.pressure;
        mouse.clickCount = finger.tapCount;
    }

    return mouse;
}

void ComponentHost::touchBegan(const eacp::Graphics::TouchEvent& event)
{
    auto isFirst = fingersDown.empty();
    fingersDown.addIfNotThere(event.id);

    if (isFirst)
    {
        mouseFinger = event.id;
        mouseFingerPosition = event.pos;

        if (getProperties().grabsFocusOnMouseDown)
            focus();

        mouseDown(touchAsMouse(event, event.pos));
        return;
    }

    if (root == nullptr)
        return;

    auto inRoot = inRootSpace(touchAsMouse(event, event.pos));
    pressGestures(event.id, inRoot, root->getComponentAt(inRoot.pos));
}

void ComponentHost::touchMoved(const eacp::Graphics::TouchEvent& event)
{
    if (mouseFinger == event.id)
    {
        auto previous = mouseFingerPosition;
        mouseFingerPosition = event.pos;
        mouseDragged(touchAsMouse(event, previous));
        return;
    }

    moveGestures(event.id, inRootSpace(touchAsMouse(event, event.pos)));
}

void ComponentHost::touchEnded(const eacp::Graphics::TouchEvent& event)
{
    fingersDown.removeAllMatches(event.id);

    auto cancelled = event.phase == eacp::Graphics::TouchPhase::Cancelled;

    if (mouseFinger == event.id)
    {
        mouseFinger.reset();

        if (cancelled)
            gestures.pointerCancelled(mousePointerId);

        mouseUp(touchAsMouse(event, mouseFingerPosition));
        return;
    }

    if (cancelled)
        gestures.pointerCancelled(event.id);
    else
        releaseGestures(event.id, inRootSpace(touchAsMouse(event, event.pos)));
}

Point ComponentHost::toRootSpace(Point position) const
{
    if (root == nullptr)
        return position;

    return {position.x - root->getBounds().x, position.y - root->getBounds().y};
}

Component* ComponentHost::findFileDropTarget(const Vector<std::string>& files,
                                             Point positionInRoot) const
{
    if (root == nullptr || files.empty() || !root->isVisible()
        || !root->hitTest(positionInRoot))
        return nullptr;

    auto* found = static_cast<Component*>(nullptr);
    auto localPoint = positionInRoot;

    for (auto* component = root; component != nullptr;
         component = visibleChildAt(*component, localPoint))
        if (asInterestedFileDropTarget(*component, files) != nullptr)
            found = component;

    return found;
}

void ComponentHost::setFileDragTarget(Component* target, Point positionInRoot)
{
    if (fileDragTarget == target)
        return;

    if (fileDragTarget != nullptr)
        if (auto* previous = dynamic_cast<FileDropTarget*>(fileDragTarget))
            previous->fileDragExit(fileDragFiles);

    fileDragTarget = target;

    if (fileDragTarget != nullptr)
        if (auto* next = dynamic_cast<FileDropTarget*>(fileDragTarget))
            next->fileDragEnter(fileDragFiles,
                                fileDragTarget->rootPointToLocal(positionInRoot));
}

bool ComponentHost::updateFileDrag(const Vector<std::string>& files, Point position)
{
    auto positionInRoot = toRootSpace(position);
    auto* target = findFileDropTarget(files, positionInRoot);

    fileDragFiles = files;

    if (target != fileDragTarget)
    {
        setFileDragTarget(target, positionInRoot);
        return target != nullptr;
    }

    if (target == nullptr)
        return false;

    if (auto* current = dynamic_cast<FileDropTarget*>(target))
        current->fileDragMove(files, target->rootPointToLocal(positionInRoot));

    return true;
}

bool ComponentHost::fileDragEnter(const Vector<std::string>& files, Point position)
{
    return updateFileDrag(files, position);
}

bool ComponentHost::fileDragMove(const Vector<std::string>& files, Point position)
{
    return updateFileDrag(files, position);
}

void ComponentHost::fileDragExit()
{
    setFileDragTarget(nullptr, {});
    fileDragFiles.clear();
}

void ComponentHost::filesDropped(const Vector<std::string>& files, Point position)
{
    auto positionInRoot = toRootSpace(position);
    auto* target = findFileDropTarget(files, positionInRoot);

    if (target != fileDragTarget)
        setFileDragTarget(nullptr, positionInRoot);

    fileDragTarget = nullptr;
    fileDragFiles.clear();

    if (target != nullptr)
        if (auto* dropTarget = dynamic_cast<FileDropTarget*>(target))
            dropTarget->filesDropped(files,
                                     target->rootPointToLocal(positionInRoot));
}

Component* ComponentHost::getRootComponent() const
{
    return root;
}

const Font& ComponentHost::getFont() const
{
    return font;
}

void ComponentHost::setTheme(const Theme& themeToUse)
{
    theme = themeToUse;

    if (auto* face = theme.find(ThemeKeys::font))
        setFont(*face);

    if (auto* backdrop = theme.find(ThemeKeys::background))
        background = *backdrop;

    if (root != nullptr)
        markTreeDirty(*root);

    repaint();
}

const Theme& ComponentHost::getTheme() const
{
    return theme;
}

ImageCache& ComponentHost::getImageCache()
{
    return imageCache;
}

int ComponentHost::getCachedImageCount() const
{
    return imageCache.size();
}

int ComponentHost::getLastImageDrawCount() const
{
    return lastImageDraws;
}

int ComponentHost::getLastClipChangeCount() const
{
    return lastClipChanges;
}

int ComponentHost::getLastComponentCount() const
{
    return lastComponentCount;
}

int ComponentHost::getLastPaintedComponentCount() const
{
    return lastPaintedComponents;
}

int ComponentHost::getLastRendererSwitchCount() const
{
    return lastRendererSwitches;
}

int ComponentHost::getLastRenderedLayerCount() const
{
    return lastRenderedLayers;
}

int ComponentHost::getFrameRequestCount() const
{
    return frameRequests;
}

int ComponentHost::getLastRenderedGPUComponentCount() const
{
    return lastRenderedGPUComponents;
}

int ComponentHost::getLastCulledGPUComponentCount() const
{
    return lastCulledGPUComponents;
}

int ComponentHost::getLastHiddenGPUComponentCount() const
{
    return lastHiddenGPUComponents;
}

int ComponentHost::getLastDroppedPathCount() const
{
    return lastDroppedPaths;
}

int ComponentHost::getLastMeshedPathCount() const
{
    return lastMeshedPaths;
}

int ComponentHost::getLastSharedMaskCount() const
{
    return lastSharedMasks;
}

Component* ComponentHost::getFocusedComponent() const
{
    return focusedComponent;
}

void ComponentHost::setTabMovesFocus(bool shouldMoveFocus)
{
    tabMovesFocus = shouldMoveFocus;
}
} // namespace eacp::UI
