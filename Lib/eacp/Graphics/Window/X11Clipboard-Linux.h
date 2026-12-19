#pragma once

#include "LinuxWindowSystem-Linux.h"
#include "X11Connection-Linux.h"

#include <string>

// Reads block the main thread while the connection is pumped.
namespace eacp::Graphics
{
class X11Clipboard
{
public:
    explicit X11Clipboard(X11Connection& connectionToUse);
    ~X11Clipboard();

    X11Clipboard(const X11Clipboard&) = delete;
    X11Clipboard& operator=(const X11Clipboard&) = delete;

    bool copyText(std::string_view text);
    bool copyFiles(const Vector<std::string>& paths);
    std::string getText();
    bool hasText();
    Vector<std::string> getFiles();
    bool hasFiles();

    // True when the event was this object's.
    bool handleEvent(const xcb_generic_event_t& event);

    void connectionLost();

private:
    enum class Content
    {
        None,
        Text,
        Files
    };

    struct Call;

    bool ensureWindow();

    constexpr xcb_connection_t* xcb() const { return connection.getConnection(); }
    constexpr const X11Atoms& atoms() const { return connection.getAtoms(); }

    xcb_window_t selectionOwner();
    bool isStaleSelectionClear();
    bool takeSelection(std::string data, Content kind);

    void serveRequest(const xcb_selection_request_event_t& request);
    bool writeRequested(const xcb_selection_request_event_t& request,
                        xcb_atom_t property);
    bool writeTargets(xcb_window_t requestor, xcb_atom_t property);
    bool writeData(xcb_window_t requestor, xcb_atom_t property, xcb_atom_t type);
    void answerRequest(const xcb_selection_request_event_t& request,
                       xcb_atom_t property);

    Vector<xcb_atom_t> offeredTargets() const;
    bool isTextTarget(xcb_atom_t target) const;

    // XCB_ATOM_NONE when the owner offers nothing this can read as text.
    xcb_atom_t pickTextTarget();
    Vector<xcb_atom_t> availableTargets();

    std::string convertSelection(xcb_atom_t target);
    std::string readProperty(xcb_atom_t& type);
    std::string readIncrementally();

    X11Connection& connection;

    xcb_window_t window = XCB_NONE;

    std::string ownedData;
    Content ownedContent = Content::None;

    bool notifyArrived = false;
    bool chunkArrived = false;
    xcb_atom_t notifyProperty = XCB_ATOM_NONE;

    int callsInFlight = 0;
    bool clearWhenIdle = false;
};
} // namespace eacp::Graphics
