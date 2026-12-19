#pragma once

#include "Clipboard.h"

namespace eacp::Clipboard
{
// Every hook is called on the message thread.
struct Backend
{
    std::function<bool(std::string_view)> copyText = [](std::string_view)
    { return false; };

    std::function<bool(const Vector<std::string>&)> copyFiles =
        [](const Vector<std::string>&) { return false; };

    std::function<std::string()> getText = [] { return std::string {}; };
    std::function<bool()> hasText = [] { return false; };

    std::function<Vector<std::string>()> getFiles = []
    { return Vector<std::string> {}; };
    std::function<bool()> hasFiles = [] { return false; };
};

// Clear the backend before the connection its hooks capture goes away.
void setBackend(Backend backend);
void clearBackend();
} // namespace eacp::Clipboard
