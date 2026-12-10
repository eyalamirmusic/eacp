#pragma once

#include "ComponentHost.h"

#include <optional>
#include <utility>

namespace eacp::UI
{
// What a HostFor sets on itself before its root goes in: the colour a frame is
// cleared to, the point size of the host's font, and whether the root takes the
// keyboard focus of the tree. Anything left unset keeps ComponentHost's default.
struct HostOptions
{
    std::optional<Color> background = std::nullopt;
    std::optional<float> fontPointSize = std::nullopt;
    bool focusRoot = false;
};

// A ComponentHost that owns the tree it draws: `root` is built from the
// arguments after the options and set as the host's root component, so a tree
// filling one view needs no host struct of its own. Being a view built from its
// arguments, it is what Graphics::runWindowedApp takes:
//
//   return Graphics::runWindowedApp<UI::HostFor<MyRoot>>(
//       windowOptions, UI::HostOptions {.fontPointSize = 13.f}, rootArgs...);
//
// A host that does more -- an update(), a render() of its own -- derives from
// it and passes its options up.
//
// Focusing the root is the tree's focus only. The native view still has to be
// the window's key view for any key to reach the tree, which is the window's
// to give it (or the caller's, by calling focus() once the window exists).
template <typename Root>
struct HostFor : ComponentHost
{
    HostFor()
        : HostFor(HostOptions {})
    {
    }

    template <typename... RootArgs>
    explicit HostFor(const HostOptions& options, RootArgs&&... rootArgs)
        : root(std::forward<RootArgs>(rootArgs)...)
    {
        if (options.background)
            setBackgroundColour(*options.background);

        if (options.fontPointSize)
            setFontPointSize(*options.fontPointSize);

        setRootComponent(root);

        if (options.focusRoot)
            root.grabKeyboardFocus();
    }

    Root root;
};
} // namespace eacp::UI
