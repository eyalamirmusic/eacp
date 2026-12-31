#pragma once

#include <eacp/Core/Process/Process.h>
#include <eacp/UI/Component/GPUComponent.h>

#include <functional>

namespace eacp::UI
{
// A component tree another process draws, shown as a component of this one. That
// process holds a RemoteViewClient. See the UI README, "RemoteView".
class RemoteView : public GPUComponent
{
public:
    enum class State
    {
        Starting,
        Running,

        // The process left so much input unanswered that more was turned away.
        // Running again once it has caught up.
        Unresponsive,

        // The process ended, never started, or speaks another protocol version.
        Ended
    };

    // Starts the process at once.
    explicit RemoteView(Processes::ProcessOptions options);

    // Kills the process if it is still running.
    ~RemoteView() override;

    // Where false, a RemoteView starts nothing and is Ended.
    static bool isSupported();

    State getState() const;

    // Zero when the process never started.
    long getProcessId() const;

    // Without waiting for it; the view is Ended once that is noticed.
    void killProcess();

    // The last frame stays up after the process ends.
    bool hasFrame() const;

    // Never from inside the constructor; may destroy the view.
    std::function<void(State)> onStateChanged = [](State) {};

    void render(GPU::Frame& frame) override;

    void mouseEnter(const MouseEvent& event) override;
    void mouseExit(const MouseEvent& event) override;
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;
    void mouseMove(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent& event) override;
    bool mouseWheelMove(const MouseEvent& event) override;
    bool mouseMagnify(const MouseEvent& event) override;

    // True while the process takes input. A key it then does not keep goes on to
    // this component's parents later, from the event loop.
    bool keyDown(const KeyEvent& event) override;
    bool keyUp(const KeyEvent& event) override;

    void focusGained() override;
    void focusLost() override;
    void focusEnteredByTab(bool forwards) override;

protected:
    void targetChanged(GPU::Frame& frame) override;
    void visibilityChanged() override;

private:
    struct Link;
    Pimpl<Link> link;
};
} // namespace eacp::UI
