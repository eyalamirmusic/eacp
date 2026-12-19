#include "FilePicker.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Strings.h>

#include <emscripten/emscripten.h>

#include <map>

// 0 when the chooser did not open, and nothing will answer.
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

// ".png,.jpg", empty for any file.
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

Vector<std::string> chooseFiles(const FilePickerOptions&)
{
    return {};
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions&)
{
    return std::nullopt;
}

std::optional<std::string> chooseDirectory()
{
    return std::nullopt;
}
} // namespace eacp::Apps

extern "C"
{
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
