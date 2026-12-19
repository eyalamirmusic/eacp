#pragma once

#include "../../Core/App/App.h"
#include "Window.h"

namespace eacp::Graphics
{
// The view, built from `args`, then a window showing it.
template <typename ViewType>
struct ViewWindow
{
    template <typename... Args>
    explicit ViewWindow(const WindowOptions& options = {}, Args&&... args)
        : view(std::forward<Args>(args)...)
        , window(view, options)
    {
    }

    ViewType view;
    Window window;
};

// Apps::run over a ViewWindow<ViewType>.
template <typename ViewType, typename... Args>
int runWindowedApp(const WindowOptions& options = {}, Args&&... args)
{
    return Apps::run<ViewWindow<ViewType>>(options, std::forward<Args>(args)...);
}

template <typename ViewType, typename... Args>
int runWindowedApp(int argc,
                   char* argv[],
                   const WindowOptions& options = {},
                   Args&&... args)
{
    Apps::setCommandLineArgs(argc, argv);
    return runWindowedApp<ViewType>(options, std::forward<Args>(args)...);
}
} // namespace eacp::Graphics
