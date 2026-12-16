#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <filesystem>
#include <string>
#include <system_error>

// The async choosers, one button each: a file, several, a filtered one, the
// photo library's images and videos one at a time and several at once, a
// folder and a save panel. Each picked path is listed with its size, so a pick
// can be checked readable on every platform: NSOpenPanel, IFileOpenDialog,
// zenity or kdialog, on iOS UIDocumentPickerViewController and
// PHPickerViewController, and on the web the browser's <input type=file>.

namespace FilePickerDemoDemo
{
using namespace eacp;

namespace
{
using Answer = std::function<void(const Vector<std::string>&)>;

struct Demo
{
    std::string label;
    std::function<void(Answer)> choose;
};

Apps::FilePickerOptions severalFiles()
{
    auto options = Apps::FilePickerOptions {};
    options.title = "Pick several files";
    options.allowMultiple = true;
    return options;
}

Apps::FilePickerOptions audioFile()
{
    auto options = Apps::FilePickerOptions {};
    options.title = "Pick an audio file";
    options.allowedExtensions = {"wav", "mp3", "m4a", "flac"};
    return options;
}

Apps::FileSaveOptions untitledText()
{
    auto options = Apps::FileSaveOptions {};
    options.suggestedName = "Untitled.txt";
    return options;
}

// The single-path choosers' answer as a list, so every button reports alike.
Apps::FileChosenCallback asList(Answer answer)
{
    return [answer = std::move(answer)](const std::optional<std::string>& path)
    { answer(path ? Vector<std::string> {*path} : Vector<std::string> {}); };
}

Vector<Demo> demos()
{
    using Apps::MediaKind;

    return {
        {"One file",
         [](Answer answer)
         { Apps::chooseFileAsync({}, asList(std::move(answer))); }},
        {"Several files",
         [](Answer answer) { Apps::chooseFilesAsync(severalFiles(), answer); }},
        {"An audio file",
         [](Answer answer)
         { Apps::chooseFileAsync(audioFile(), asList(std::move(answer))); }},
        {"A photo",
         [](Answer answer)
         { Apps::chooseMediaAsync({.kind = MediaKind::images}, answer); }},
        {"Several photos",
         [](Answer answer)
         {
             Apps::chooseMediaAsync(
                 {.kind = MediaKind::images, .allowMultiple = true}, answer);
         }},
        {"A video",
         [](Answer answer)
         { Apps::chooseMediaAsync({.kind = MediaKind::videos}, answer); }},
        {"Photos and videos",
         [](Answer answer)
         { Apps::chooseMediaAsync({.allowMultiple = true}, answer); }},
        {"A folder",
         [](Answer answer)
         { Apps::chooseDirectoryAsync({}, asList(std::move(answer))); }},
        {"Save as",
         [](Answer answer)
         { Apps::chooseSaveFileAsync(untitledText(), asList(std::move(answer))); }},
    };
}

std::string describe(const std::string& path)
{
    auto error = std::error_code {};
    auto size = std::filesystem::file_size(path, error);

    if (error)
        return path;

    return Strings::format("{} ({} bytes)", path, size);
}

constexpr auto shownPaths = 8;

struct Content final : UI::Component
{
    Content()
    {
        for (auto& demo: all)
        {
            auto& button = buttons.createNew(demo.label);
            button.onClick = [this, &demo] { choose(demo); };
            addAndMakeVisible(button);
        }

        summary.setFontSize(15.f);
        addAndMakeVisible(summary);

        for (auto index = 0; index < shownPaths; ++index)
            addAndMakeVisible(paths.createNew());
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);
        auto isNarrow = area.w < 560.f;
        auto column = isNarrow ? area : area.removeFromLeft(200.f);

        for (auto& button: buttons)
        {
            button->setBounds(column.removeFromTop(36.f));
            column.removeFromTop(8.f);
        }

        if (isNarrow)
            area = column;
        else
            area.removeFromLeft(24.f);

        summary.setBounds(area.removeFromTop(36.f));

        for (auto& path: paths)
            path->setBounds(area.removeFromTop(24.f));
    }

private:
    void choose(const Demo& demo)
    {
        summary.setText(demo.label + ": choosing...");
        demo.choose([this, label = demo.label](const Vector<std::string>& picked)
                    { show(label, picked); });
    }

    void show(const std::string& label, const Vector<std::string>& picked)
    {
        summary.setText(
            picked.empty() ? label + ": nothing picked"
                           : Strings::format("{}: {} picked", label, picked.size()));

        for (auto index = 0; index < paths.size(); ++index)
            paths[index]->setText(index < picked.size() ? describe(picked[index])
                                                        : std::string {});
    }

    Vector<Demo> all = demos();
    OwnedVector<UI::Button> buttons;
    UI::Label summary {"Nothing picked yet"};
    OwnedVector<UI::Label> paths;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "File Picker Demo", .width = 900, .height = 560};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace FilePickerDemoDemo

EACP_DEMO(FilePickerDemo)
{
    return eacp::Apps::run<App>();
}
