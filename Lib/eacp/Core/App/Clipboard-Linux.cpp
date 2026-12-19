#include "Clipboard-Linux.h"

namespace eacp::Clipboard
{
namespace
{
// Message thread only.
Backend& clipboardBackend()
{
    static auto backend = Backend {};
    return backend;
}
} // namespace

void setBackend(Backend backend)
{
    clipboardBackend() = std::move(backend);
}

void clearBackend()
{
    clipboardBackend() = Backend {};
}

bool copyText(std::string_view text)
{
    return clipboardBackend().copyText(text);
}

std::string getText()
{
    return clipboardBackend().getText();
}

bool hasText()
{
    return clipboardBackend().hasText();
}

bool copyFiles(const Vector<std::string>& paths)
{
    return clipboardBackend().copyFiles(paths);
}

Vector<std::string> getFiles()
{
    return clipboardBackend().getFiles();
}

bool hasFiles()
{
    return clipboardBackend().hasFiles();
}
} // namespace eacp::Clipboard
