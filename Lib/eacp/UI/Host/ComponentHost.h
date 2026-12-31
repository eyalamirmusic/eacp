#pragma once

#include "../Component/Component.h"
#include "../DragAndDrop/FileDropTarget.h"
#include "../Gestures/Gestures.h"
#include "../Render/DrawPlayer.h"
#include "../Render/ImageCache.h"
#include "../Render/MaskCache.h"
#include "../Widgets/ThemeKeys.h"

#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/GPU/View/GPUView.h>
#include <eacp/GPUWidgets/Path/CoverageBatch.h>
#include <eacp/Graphics/Helpers/DisplayLink.h>
#include <eacp/Text/TextRenderer.h>

#include <memory>
#include <optional>

namespace eacp::UI
{
// The one native view a whole component tree lives in. See the UI README,
// "How a frame is built".
class ComponentHost : public GPU::GPUView
{
public:
    ComponentHost();
    ~ComponentHost() override;

    // Not owned: the component has to outlive the host. It is resized to fill
    // the host (inside the safe area), so its own bounds are ignored.
    void setRootComponent(Component& newRoot);
    Component* getRootComponent() const;

    // On by default; zero insets on a desktop. The background fills the whole
    // view either way.
    void setRespectsSafeArea(bool shouldRespect);
    bool getRespectsSafeArea() const;

    // Lets go of the root and of every mask, glyph, gradient and image drawn for
    // it. The next root draws as in a new host, without building the renderers
    // again. Never while rendering.
    void forgetContent();

    // In the view's coordinates.
    Rect getRootBounds() const;

    void setBackgroundColour(const Color& colour);

    // The face every component starts painting in.
    void setFont(const Font& font);
    const Font& getFont() const;

    void setFontPointSize(float points);
    void setFontFamily(const std::string& family);

    // Empty until set, which reads as defaultTheme(). A theme holding
    // ThemeKeys::font or ThemeKeys::background also sets the host's face or
    // backdrop. Repaints the whole tree.
    void setTheme(const Theme& theme);
    const Theme& getTheme() const;

    // Callable before the first frame. A component asks through
    // Component::measureText instead.
    float measureText(std::string_view text, const Font& font) const;

    // measureText's width and, in points, the metrics of each face the text is
    // drawn in, fallback faces included.
    Text::MeasuredText measureTextWithFaces(std::string_view text,
                                            const Font& font) const;

    float getLineHeight(const Font& font) const;
    float getAscent(const Font& font) const;

    // Positive, without the line gap.
    float getDescent(const Font& font) const;
    FontMetrics getFontMetrics(const Font& font) const;

    // See ImageCache for who keeps a texture alive.
    ImageCache& getImageCache();

    int getCachedImageCount() const;
    int getLastImageDrawCount() const;

    // Batch breaks in the last frame.
    int getLastClipChangeCount() const;
    int getLastComponentCount() const;

    // The repaint()s the last frame answered: zero for a settled tree.
    int getLastPaintedComponentCount() const;

    // See DrawPlayer::getRendererSwitchCount.
    int getLastRendererSwitchCount() const;

    int getLastRenderedLayerCount() const;

    // Times a component or layer in the tree has asked for a frame, ever.
    int getFrameRequestCount() const;

    // Disjoint; a GPUComponent on screen with nothing new to render is in none.
    int getLastRenderedGPUComponentCount() const;
    int getLastCulledGPUComponentCount() const;
    int getLastHiddenGPUComponentCount() const;

    // Shapes the coverage atlas had no room for, which draw as nothing until it
    // is next rebuilt.
    int getLastDroppedPathCount() const;

    // Called once on the way up and once on the way back down.
    std::function<void(int droppedCount)> onPathsDropped = [](int) {};

    // See PathShape::Backing.
    int getLastMeshedPathCount() const;
    int getLastSharedMaskCount() const;

    // Room reserved rather than room used.
    float getAtlasFillFraction() const;
    int getAtlasSize() const;

    // See CoverageAtlas::setQuietWalksToShrink.
    void setAtlasQuietWalksToShrink(int walks);

    // Returns how many were painted. render() calls it first; callable without
    // drawing, to warm a tree up before it is shown.
    int paintDirtyComponents();

    void resized() override;
    void render(GPU::Frame& frame) override;
    void safeAreaInsetsChanged() override;

    void repaint();

    // For a host in no window: every repaint() calls it instead, also from inside
    // render(). Answer later, with one renderOffscreen() for any number of calls.
    void setFrameDriver(Callback onFrameNeeded);
    bool hasFrameDriver() const;

    // The host's own display link calls this while anything animates.
    void advanceAnimations(double seconds);
    bool isAnimating() const;

    // On by default; off leaves advanceAnimations to the caller.
    void setAnimationClockEnabled(bool shouldRun);

    // Zero (the default) ticks at the display's refresh.
    void setAnimationMaxFps(int fps);
    int getAnimationMaxFps() const;

    // Null sends keys to the root. Calls focusLost, then focusGained, and asks
    // the window for the keyboard.
    void setFocusedComponent(Component* component);
    Component* getFocusedComponent() const;

    // Every press closes the edit menu; whether it was open as the last one began.
    bool didPressFindEditMenuOpen() const;

    // On by default.
    void setTabMovesFocus(bool shouldMoveFocus);

    // On by default. Off, Tab past the last or first component is passed on.
    void setTabWraps(bool shouldWrap);

    // Focuses the first component Tab stops at, or the last when backwards.
    void focusByTab(bool forwards);

    // For a key `keptBy` consumed and later found not to be its own: offers it to
    // everything that would have had it next, Tab and parent views included.
    void passKeyOnFrom(Component& keptBy, const eacp::Graphics::KeyEvent& event);

    // The pointer is gone and a held button will never come up: the pressed
    // component gets mouseCancel, and nothing stays hovered.
    void cancelMouse();

    // The view's mouse cursor changed.
    Callback onMouseCursorChanged = [] {};

    void keyDown(const eacp::Graphics::KeyEvent& event) override;
    void keyUp(const eacp::Graphics::KeyEvent& event) override;

    // For a cursor that changed without the pointer moving.
    // Component::setMouseCursor already calls it for the hovered component.
    void updateMouseCursor();

    void mouseDown(const eacp::Graphics::MouseEvent& event) override;
    void mouseUp(const eacp::Graphics::MouseEvent& event) override;
    void mouseDragged(const eacp::Graphics::MouseEvent& event) override;
    void mouseMoved(const eacp::Graphics::MouseEvent& event) override;
    void mouseExited(const eacp::Graphics::MouseEvent& event) override;
    void mouseWheel(const eacp::Graphics::MouseEvent& event) override;
    void mouseMagnify(const eacp::Graphics::MouseEvent& event) override;

    // See the UI README, "Gestures".
    void touchBegan(const eacp::Graphics::TouchEvent& event) override;
    void touchMoved(const eacp::Graphics::TouchEvent& event) override;
    void touchEnded(const eacp::Graphics::TouchEvent& event) override;

    // On from construction; setAcceptsFileDrops(false) lets drops pass.
    bool fileDragEnter(const Vector<std::string>& files, Point position) override;
    bool fileDragMove(const Vector<std::string>& files, Point position) override;
    void fileDragExit() override;
    void filesDropped(const Vector<std::string>& files, Point position) override;

    Component* findFileDropTarget(const Vector<std::string>& files,
                                  Point positionInRoot) const;

protected:
    void deviceRestored() override;

private:
    friend class Component;
    friend class PathShape;

    void componentDeleted(Component& component);
    void subtreeDetached(Component& subtree);

    void startAnimating(Component& component);
    void stopAnimating(Component& component);
    bool isAnimating(const Component& component) const;
    void forgetAnimationsIn(Component& subtree);

    void subtreeAttached(Component& subtree);

    void startAnimationClock();
    void retireAnimationClockWhenIdle();
    bool needsAnimationClock() const;

    eacp::Graphics::MouseEvent
        inRootSpace(const eacp::Graphics::MouseEvent& event) const;

    Component* findTouchInterceptor(Component* from,
                                    const eacp::Graphics::MouseEvent& event);
    void handTouchTo(Component& interceptor,
                     const eacp::Graphics::MouseEvent& event);
    void settleTouchDrag(const eacp::Graphics::MouseEvent& event);
    bool wasTouchTap(const eacp::Graphics::MouseEvent& event) const;

    void gestureAdded();
    void gestureRemoved(Gesture& gesture);
    static bool hasGestures(const Component& subtree);

    // Nearest first.
    static Vector<Gesture*> gesturesFrom(Component* pressed);

    static eacp::Graphics::MouseEvent
        touchAsMouse(const eacp::Graphics::TouchEvent& finger, Point previous);

    GesturePointer
        gesturePointer(int id, Point rootPosition, double time, int tapCount);
    void pressGestures(int id,
                       const eacp::Graphics::MouseEvent& event,
                       Component* hit);
    void moveGestures(int id, const eacp::Graphics::MouseEvent& event);
    void releaseGestures(int id, const eacp::Graphics::MouseEvent& event);

    bool allowsGesture(Gesture& gesture);
    void gestureRecognised(Gesture& gesture);
    void tickGesturesIfWaiting();

    bool offerMagnifyToGestures(Component& component,
                                const eacp::Graphics::MouseEvent& event);

    // Returns whether this subtree still has work waiting.
    bool recordComponent(Component& component);

    void recordTree();
    void recordDirtyTree();
    void record(Component& component);

    // A null painter is a layer's own onPaint.
    static void markLayersUsedElsewhere(const DrawList& list,
                                        const Component* painter);

    void requestFrame();

    void playComponent(Component& component,
                       DrawPlayer& player,
                       Point origin,
                       const Rect& clip);
    void playSubtree(Component& component,
                     DrawPlayer& player,
                     Point origin,
                     const Rect& clip);

    static void markTreeDirty(Component& component);
    static void notifyFontChanged(Component& component);

    struct PathWalk
    {
        bool deferDrops = false;
        bool atlasMoved = false;
        int dropped = 0;
        int deferred = 0;
        int meshed = 0;
        int shared = 0;
    };

    void setSurfaceSize(Point size);

    void renderLayers(GPU::Frame& frame);
    void renderLayers(Component& component,
                      GPU::Frame& frame,
                      Point origin,
                      const Rect& clip);
    void recordLayer(Layer& layer, DrawList& list);
    void renderLayer(Layer& layer, GPU::Frame& frame, Point devicePixelPhase);
    void renderOwnPass(Layer& layer, GPU::Frame& frame);
    bool renderFrameLayer(Layer& layer,
                          GPU::Frame& frame,
                          const Rect& visibleLocal,
                          bool earlierLayerRendered);
    void playContent(Layer& layer, DrawPlayer& player, Point shift);

    void markGPUComponentsHidden(Component& component);
    void dropLayerTextures(Component& component);
    void notifyDeviceRestored(Component& component);

    // Returns whether anything was painted.
    bool recordContent(Layer& layer);

    void rasterizePaths(GPU::Frame& frame);
    void rasterizeDirtyPaths(Component& component,
                             GPUWidgets::CoverageBatch& batch,
                             PathWalk& walk,
                             Point parentOrigin = {});
    void markAllPathsDirty(Component& component);

    // Returns whether it walked the tree again.
    bool rasterizePathsSetWhilePainting(GPU::Frame& frame);

    void markOwnersOfDirtyPaths(Component& component);
    void reportDroppedPaths(int count);

    MouseEvent makeEvent(const Component& target,
                         const eacp::Graphics::MouseEvent& event) const;

    Point toRootSpace(Point position) const;
    void setFileDragTarget(Component* target, Point positionInRoot);
    bool updateFileDrag(const Vector<std::string>& files, Point position);

    void updateHover(Component* target, const eacp::Graphics::MouseEvent& event);
    void setHoveredComponent(Component* component,
                             const eacp::Graphics::MouseEvent& event);

    bool dispatchKey(const eacp::Graphics::KeyEvent& event, bool isDown);
    static bool offerKeyUpwards(Component* first,
                                const eacp::Graphics::KeyEvent& event,
                                bool isDown);
    void moveFocusByTabTo(Component& component, bool forwards);

    // Returns the component that took focus, or null.
    Component* moveFocusToPressed(Component* pressed);
    void focusTapped(Component* pressed);

    bool moveFocusByTab(const eacp::Graphics::KeyEvent& event);

    Component* root = nullptr;

    std::optional<Callback> frameDriver;

    Color background = defaultTheme().get(ThemeKeys::background);

    Font font = defaultTheme().get(ThemeKeys::font);

    Theme theme;

    std::optional<CoverageAtlas> paths;
    int atlasQuietWalks = CoverageAtlas::defaultQuietWalksToShrink;
    MaskCache masks;

    mutable std::optional<GradientRamps> ramps;

    std::optional<GPUWidgets::CoverageBatch> pathBatch {std::in_place};
    std::optional<GPUWidgets::CoverageBatch> paintPathBatch {std::in_place};

    std::optional<ShapeBatch> shapes;
    std::optional<MeshBatch> meshes;
    std::optional<ImageBatch> images;
    std::optional<LayerRenderer> layers;

    ImageCache imageCache;

    mutable std::optional<Text::TextRenderer> text;

    Text::TextRenderer& renderer() const;
    GradientRamps& gradientRamps() const;

    float lastPathScale = 0.f;
    float lastRecordScale = 0.f;

    Point dragOrigin;
    Point lastMousePosition;

    Component* mouseDownTarget = nullptr;
    int pressClickCount = 1;
    bool pressFoundEditMenuOpen = false;

    Component* hoveredComponent = nullptr;
    Component* focusedComponent = nullptr;

    Component* fileDragTarget = nullptr;
    Vector<std::string> fileDragFiles;

    bool tabMovesFocus = true;
    bool tabWraps = true;
    bool respectsSafeArea = true;

    struct TouchGesture
    {
        bool active = false;
        bool settled = false;
        double downTime = 0.0;
        bool handedOff = false;
    };

    TouchGesture touch;

    GestureArena gestures;
    double gestureTime = 0.0;

    static constexpr int mousePointerId = -1;
    eacp::Graphics::MouseEvent lastPressEvent;

    PinchGesture* magnifyingGesture = nullptr;

    Vector<int> fingersDown;
    std::optional<int> mouseFinger;
    Point mouseFingerPosition;

    // Null entries are swept once a walk is over.
    Vector<Component*> animating;
    bool advancingAnimations = false;

    OwningPointer<Threads::DisplayLink> animationClock;
    int animationMaxFps = 0;
    bool animationClockEnabled = true;
    bool animationClockRetiring = false;

    Threads::AsyncScope async;

    int lastClipChanges = 0;
    int lastRendererSwitches = 0;
    int lastComponentCount = 0;
    int lastPaintedComponents = 0;
    int paintedThisWalk = 0;
    int lastDroppedPaths = 0;
    int lastMeshedPaths = 0;
    int lastSharedMasks = 0;
    int lastRenderedLayers = 0;
    int frameRequests = 0;
    int lastRenderedGPUComponents = 0;
    int lastCulledGPUComponents = 0;
    int lastHiddenGPUComponents = 0;
    int renderedGPUComponentsThisWalk = 0;
    int culledGPUComponentsThisWalk = 0;
    int hiddenGPUComponentsThisWalk = 0;

    Component* recordingContent = nullptr;

    bool painting = false;
    bool pathsSetWhilePainting = false;

    int lastImageDraws = 0;
};
} // namespace eacp::UI
