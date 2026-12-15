#include "App.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Strings.h>

#include <emscripten/emscripten.h>

#include <map>

// The browser's file chooser, a hidden <input type=file> (FilePicker-Web.js).
// A page can open it only from inside a user gesture and never waits for it,
// so only the async choosers pick; the picked files arrive as data, and are
// written into the in-memory file system under tempDirectory() before
// onChosen hears of them, so the answer is paths like on every platform. The
// save and folder choosers are the blocking ones run later, which answer
// std::nullopt here.

// Opens the chooser for pick `id`: 1 when it opened, 0 when there is no
// document or the browser refused it (no user gesture), in which case nothing
// will answer.
extern "C" int eacp_web_choose_files(int id, const char* accept, int multiple);

namespace eacp::Apps
{
namespace
{
struct WebFilePick
{
    FilesChosenCallback onChosen = [](const Vector<std::string>&) {};
    Vector<std::string> paths;
};

std::map<int, WebFilePick>& webFilePicks()
{
    static auto picks = std::map<int, WebFilePick> {};
    return picks;
}

int nextWebFilePick()
{
    static auto next = 0;
    return ++next;
}

// The input's accept attribute: ".png,.jpg", empty for any file.
std::string webAcceptList(const Vector<std::string>& extensions)
{
    auto accepted = Vector<std::string> {};

    for (auto& extension: extensions)
        if (!extension.empty())
            accepted.add(extension.front() == '.' ? extension : "." + extension);

    return Strings::join(accepted, ",");
}

void finishWebFilePick(int id)
{
    auto& picks = webFilePicks();
    auto found = picks.find(id);

    if (found == picks.end())
        return;

    auto pick = std::move(found->second);
    picks.erase(found);
    pick.onChosen(pick.paths);
}
} // namespace

void chooseFilesAsync(const FilePickerOptions& options, FilesChosenCallback onChosen)
{
    auto id = nextWebFilePick();
    webFilePicks()[id].onChosen = std::move(onChosen);

    auto accept = webAcceptList(options.allowedExtensions);

    if (eacp_web_choose_files(id, accept.c_str(), options.allowMultiple ? 1 : 0)
        == 0)
        Threads::callAsync([id] { finishWebFilePick(id); });
}

void chooseSaveFileAsync(const FileSaveOptions& options, FileChosenCallback onChosen)
{
    Detail::runChooserLater([options] { return chooseSaveFile(options); },
                            std::move(onChosen));
}

void chooseDirectoryAsync(const FilePickerOptions&, FileChosenCallback onChosen)
{
    Detail::runChooserLater([] { return chooseDirectory(); }, std::move(onChosen));
}
} // namespace eacp::Apps

extern "C"
{
    // Where the page puts the files it hands over: the picked ones and a
    // window's dropped ones, each pick or drop in a folder of its own under it.
    EMSCRIPTEN_KEEPALIVE const char* eacp_web_temp_directory()
    {
        static auto directory = std::string {};
        directory = eacp::FilePath::tempDirectory().str();
        return directory.c_str();
    }

    EMSCRIPTEN_KEEPALIVE void eacp_web_files_chosen_add(int id, const char* path)
    {
        auto& picks = eacp::Apps::webFilePicks();
        auto found = picks.find(id);

        if (found != picks.end())
            found->second.paths.add(path);
    }

    EMSCRIPTEN_KEEPALIVE void eacp_web_files_chosen_done(int id)
    {
        eacp::Apps::finishWebFilePick(id);
    }
}
