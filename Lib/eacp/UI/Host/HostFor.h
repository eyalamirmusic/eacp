#pragma once

#include "ComponentHost.h"

#include <optional>
#include <utility>

namespace eacp::UI
{
// Anything left unset keeps ComponentHost's default.
struct HostOptions
{
    std::optional<Color> background = std::nullopt;
    std::optional<float> fontPointSize = std::nullopt;
    bool focusRoot = false;
};

// A ComponentHost that owns its root, built from the arguments after the
// options. See the UI README, "A host that owns its root".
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
