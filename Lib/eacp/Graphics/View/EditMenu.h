#pragma once

#include "../Primitives/Primitives.h"

#include <eacp/Core/Utils/Common.h>

#include <functional>

namespace eacp::Graphics
{
enum class EditAction
{
    Cut,
    Copy,
    Paste,
    SelectAll
};

struct EditMenu
{
    // What the menu points at, in the points of the view showing it. Asked again
    // whenever it may have moved.
    std::function<Rect()> target = [] { return Rect {}; };

    Vector<EditAction> actions;

    // Called with the menu already closed; may show another.
    std::function<void(EditAction)> onAction = [](EditAction) {};
};
} // namespace eacp::Graphics
