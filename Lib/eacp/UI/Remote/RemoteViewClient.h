#pragma once

#include <eacp/Core/App/App.h>
#include <eacp/UI/Host/ComponentHost.h>

#include <utility>

namespace eacp::UI
{
// The other end of a RemoteView: draws a component tree, with no window, into
// the view that started this process. Main thread only, inside Apps::run.
class RemoteViewClient
{
public:
    // Not owned: the component has to outlive the client. Hides the Dock icon.
    explicit RemoteViewClient(Component& root);
    ~RemoteViewClient();

    RemoteViewClient(const RemoteViewClient&) = delete;
    RemoteViewClient& operator=(const RemoteViewClient&) = delete;

    // Whether a RemoteView started this process. False once a client was made.
    static bool isRequested();

    // For the theme, the font and the background.
    ComponentHost& getHost();

    // Once, when the view is gone or was never there.
    Callback onDisconnected = [] { Apps::quit(); };

private:
    struct Link;
    Pimpl<Link> link;
};

template <typename Root>
struct RemoteViewApp
{
    Root root;
    RemoteViewClient client {root};
};

// The main() of a process that only ever shows Root in a RemoteView.
template <typename Root>
int runRemoteView(int argc, char* argv[])
{
    return Apps::run<RemoteViewApp<Root>>(argc, argv);
}
} // namespace eacp::UI
