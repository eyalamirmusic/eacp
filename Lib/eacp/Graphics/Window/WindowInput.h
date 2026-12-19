#pragma once

#include "../View/View.h"

namespace eacp::Graphics
{

// Every key and mouse event a window gets, before its views, and every key
// focus change. Main thread.
struct WindowInputListener
{
    virtual ~WindowInputListener() = default;

    virtual void windowKeyEvent(const KeyEvent&);
    virtual void windowMouseEvent(const MouseEvent&);
    virtual void windowActivationChanged(bool);
};

// A listener removes itself before it is destroyed; the window outlives it.
class WindowInputTap
{
public:
    void addListener(WindowInputListener& listener);
    void removeListener(WindowInputListener& listener);

    void keyEvent(const KeyEvent& event) const;
    void mouseEvent(const MouseEvent& event) const;
    void activationChanged(bool isKey);

    constexpr bool isActive() const { return active; }

private:
    Vector<WindowInputListener*> listeners;
    bool active = false;
};

} // namespace eacp::Graphics
