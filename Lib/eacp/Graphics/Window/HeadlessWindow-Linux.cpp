#include "LinuxWindowNative-Linux.h"

namespace eacp::Graphics
{
namespace
{
struct HeadlessViewSurfaceBackend final : ViewSurfaceBackend
{
    std::unique_ptr<ViewSurfaceNative> createSurface(View&, ViewSurface&) override
    {
        return {};
    }
};

struct HeadlessWindowNative final
    : LinuxWindowNative
    , LinuxWindowSurface
{
    HeadlessWindowNative(const WindowOptions& options, WindowEvents& events)
        : state(*this, options, events)
    {
        viewSurfaces = std::make_unique<HeadlessViewSurfaceBackend>();
    }

    ~HeadlessWindowNative() override { linuxUnbindWindow(*this); }

    LinuxWindowState& getState() override { return state; }

    void* getHandle() override { return nullptr; }

    void setVisible(bool) override {}

    void setSize(Point newSize) override { state.resizeTo(newSize); }

    void setTitle(const std::string& newTitle) override { state.title = newTitle; }

    void minimize() override {}
    void toggleMaximize() override {}

    void setFullScreen(bool) override {}

    void setMouseLocked(bool locked) override { mouseLockIntent = locked; }

    bool isKeyPressed(uint16_t) override { return false; }
    ModifierKeys getModifiers() override { return {}; }

    LinuxWindowState state;
};
} // namespace

std::unique_ptr<LinuxWindowNative>
    makeHeadlessWindowNative(const WindowOptions& options, WindowEvents& events)
{
    return std::make_unique<HeadlessWindowNative>(options, events);
}
} // namespace eacp::Graphics
