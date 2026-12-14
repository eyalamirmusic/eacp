#include "Clipboard.h"

#include "../Threads/EventLoop.h"
#include "../Threads/Mutex.h"
#include "../Threads/ThreadUtils.h"
#include "../Utils/Logging.h"

#include <emscripten/emscripten.h>

// A page reads the system clipboard only asynchronously, or inside the user's
// own paste, so reads here answer from a mirror: what this program last
// copied, or what Clipboard-Web.js last saw arrive on the page. Writes go to
// both. Every DOM call is the browser main thread's.

extern "C" void eacp_web_clipboard_write(const char* text, int length);

namespace eacp::Clipboard
{
namespace
{
struct Mirror
{
    void set(std::string_view newText)
    {
        auto lock = Threads::ScopedLock {mutex};
        text = std::string {newText};
    }

    std::string get()
    {
        auto lock = Threads::ScopedLock {mutex};
        return text;
    }

    bool hasText()
    {
        auto lock = Threads::ScopedLock {mutex};
        return !text.empty();
    }

    Threads::Mutex mutex;
    std::string text;
};

Mirror& mirror()
{
    static auto instance = Mirror {};
    return instance;
}

void writeToPage(const std::string& text)
{
    eacp_web_clipboard_write(text.c_str(), (int) text.size());
}
} // namespace

bool copyText(std::string_view text)
{
    auto copy = std::string {text};
    mirror().set(copy);

    if (Threads::isMainThread())
        writeToPage(copy);
    else
        Threads::callAsync([copy] { writeToPage(copy); });

    return true;
}

std::string getText()
{
    return mirror().get();
}

bool hasText()
{
    return mirror().hasText();
}

bool copyFiles(const Vector<std::string>&)
{
    LOG("Clipboard: copying files is not supported on the web, whose clipboard "
        "holds no file paths");
    return false;
}

Vector<std::string> getFiles()
{
    return {};
}

bool hasFiles()
{
    return false;
}
} // namespace eacp::Clipboard

extern "C" EMSCRIPTEN_KEEPALIVE void eacp_web_clipboard_received(const char* text,
                                                                 int length)
{
    eacp::Clipboard::mirror().set({text, (std::size_t) length});
}
