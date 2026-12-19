#pragma once

#include "../DComp-Windows.h"

#include "../View/View.h"

#include <ole2.h>

#include <bitset>
#include <memory>
#include <optional>

namespace eacp::Graphics
{

// Main thread only.
HWND findHostHwndForView(View* view);

// What View::setMouseCursor calls; acts only when the pointer is over `hwnd` or
// `hwnd` holds the capture.
void refreshHostCursor(HWND hwnd);

// False for an unknown or null HWND.
bool isHostWindowTransparent(HWND hwnd);

void repaintViewTree(View* view);

struct OleFileDrag
{
    IDataObject* data = nullptr;
    DWORD keyState = 0;
    DWORD allowedEffects = DROPEFFECT_NONE;
};

// Valid only during the host's fileDragEnter, fileDragMove or filesDropped call;
// empty outside one.
OleFileDrag currentOleFileDrag(HWND hwnd);

// Shared by Window and EmbeddedView, each of which registers its own window
// class and creates the HWND.
struct CompositionHostWindow
{
    void initializeComposition(bool topMost);

    float getDpiScale() const;

    // 0 goes back to the window's own DPI.
    void setDpiScaleOverride(float scale);

    void rescaleRootVisualToDpi();

    void attachContentView(View* view);
    void ensureAllLayersRendered(const View* view) const;

    bool isKeyPressed(uint16_t vk) const;
    bool isShiftPressed() const;
    bool isControlPressed() const;
    bool isAltPressed() const;
    bool isCommandPressed() const;
    ModifierKeys getModifiers() const;

    // Engaged only while the HWND has focus; MouseEvent::delta carries the
    // motion in points.
    void setMouseLocked(bool locked);

    // False when there is no view to ask or the mouse lock hides the pointer.
    bool applyCursorUnderPointer();
    void refreshCursor();
    constexpr bool isMouseLocked() const { return mouseLockIntent; }

    // Call from the owning surface's destructor.
    void teardown();

    bool fileDragOver(const Vector<std::string>& files,
                      POINT screenPixels,
                      const OleFileDrag& drag);
    void fileDragLeave();
    bool fileDrop(const Vector<std::string>& files,
                  POINT screenPixels,
                  const OleFileDrag& drag);

    const OleFileDrag& getRoutedOleFileDrag() const { return routedOleFileDrag; }

    // nullopt for a message the surface's own WndProc must handle.
    std::optional<LRESULT>
        handleCommonMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    HWND hwnd = nullptr;
    View* contentView = nullptr;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual2> rootVisual;

    uint64_t generation = 0;
    bool topMostTarget = false;
    bool transparentBackground = false;
    float dpiScaleOverride = 0.f;

    std::bitset<256> keyState;
    bool trackingMouseLeave = false;

    bool mouseButtonHeld = false;
    MouseButton heldMouseButton = MouseButton::Left;

    std::function<void(int widthInPoints, int heightInPoints)> onContentResized;

private:
    void engageMouseLock();
    void disengageMouseLock();
    void clipCursorToClient() const;
    POINT clientCenter() const;
    void handleLockedMouseMove(LPARAM lParam);

    void registerFileDrops();
    void revokeFileDrops();
    View* fileDropViewAt(Point position) const;

    IDropTarget* fileDropTarget = nullptr;
    View* fileDragView = nullptr;
    OleFileDrag routedOleFileDrag;

    void fillWindowBackground(HDC dc) const;
    void resizeContentViewToClient();
    void layOutContentView();
    void ensureMouseLeaveTracking();
    void dispatchMouseToContentView(MouseEvent event);
    bool dispatchZoomGesture(LPARAM lParam);

    POINT toScreenPixels(Point position) const;
    Point fromScreenPixels(POINT screenPixels) const;

    POINT mouseDownScreenPosition {};
    std::optional<Point> lastPointerPosition;

    double zoomGestureDistance = 0.0;

    void ensureRawMouseRegistered();
    void accumulateRawMouseMovement(LPARAM lParam);

    bool rawMouseRegistered = false;
    Point rawMouseMovement;

    std::shared_ptr<CompositionHostWindow*> lifetime {
        std::make_shared<CompositionHostWindow*>(this)};

    void ensureAllLayersRendered(const View* view, float dpiScale) const;
    void dispatchKeyEvent(UINT msg, WPARAM wParam, LPARAM lParam);
    void synthesizeMouseUpOnCaptureLoss();
    std::string takePendingCharacters() const;

    bool mouseLockIntent = false;
    bool mouseLockEngaged = false;

    std::shared_ptr<void> appliedImageCursor;
    bool hostMinimized = false;
};

} // namespace eacp::Graphics
