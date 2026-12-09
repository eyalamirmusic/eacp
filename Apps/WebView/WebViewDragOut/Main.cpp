#include <eacp/WebView/WebView.h>
#include <eacp/Core/Utils/Files.h>
#include <WebViewDragOutResources.h>

#include <Gallery/Demo.h>

namespace WebViewDragOutDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
constexpr auto category = "DragOutApp";

// The custom URL scheme this app serves its on-disk files over. The page
// references files as `audiofile:///abs/path.wav`; the app registers and owns
// the provider for it below (see diskFileProvider / dragOutOptions).
constexpr auto audioScheme = "audiofile";

constexpr auto audioFilePattern =
    "*.wav; *.mp3; *.aif; *.aiff; *.flac; *.m4a; *.aac; *.ogg";

FilePath bundledAssetDir()
{
    return FilePath::tempDirectory() / "eacp-dragout";
}

// Embedded app resources + the `audiofile` scheme that streams the listed
// files off disk into the page's inline players, in bounded chunks with Range
// support (fileStreamProvider does the disk reading, MIME, and sandboxing).
// The roots bound which directories the page may read: only ~/Downloads and
// the extracted bundled assets, nothing else on disk.
WebView::Options dragOutOptions()
{
    auto options = embeddedOptions(category);
    options.streamingSchemes[audioScheme] = fileStreamProvider(
        {FilePath::downloadsDirectory().str(), bundledAssetDir().str()});
    return options;
}

// Materialise an embedded resource to a temp file so it has a real path the OS
// can copy when dragged out. Returns the absolute path, or empty if missing.
std::string extractBundledAsset(const std::string& name)
{
    auto asset = ResEmbed::get(name, category);

    if (!asset)
        return {};

    auto path = bundledAssetDir() / name;
    Files::writeFile(path, asset.toStringView());

    return path.str();
}

WebView::DraggableFileList buildFileList()
{
    auto list = WebView::DraggableFileList {};

    // Bundled ResEmbed assets first, to show embedded resources drag out too.
    for (const auto* name: {"sample.png", "sample.mp3"})
    {
        auto path = extractBundledAsset(name);
        if (!path.empty())
            list.files.push_back({path, name});
    }

    // Then real audio files from ~/Downloads.
    auto audioOnly = Files::DirectoryOptions {.pattern = audioFilePattern};

    for (const auto& file:
         Files::listFiles(FilePath::downloadsDirectory(), audioOnly))
        list.files.push_back({file.str(), file.fileName()});

    return list;
}
} // namespace

// App API exposed over the bridge. `listFiles` is the only app-specific
// command; `armFileDrag` is a built-in the WebViewBridge registers for every
// app. The page invokes both via window.eacp.invoke(...).
class DragOutApi
{
public:
    DragOutApi()
        : fileList(buildFileList())
    {
    }

    void reflect(Miro::ApiReflector& r) { r.commands<&DragOutApi::listFiles>(); }

    WebView::DraggableFileList listFiles() const { return fileList; }

private:
    WebView::DraggableFileList fileList;
};

struct MyApp
{
    MyApp() { setApplicationMenuBar(buildDefaultWebViewMenuBar(), window); }

    // api declared first -> destructed last (after the bridge tears down its
    // handlers/listeners, which hold &api).
    DragOutApi api;
    WebView webView {dragOutOptions()};
    WebViewBridge transport {webView, api};
    Window window {webView};
};
} // namespace WebViewDragOutDemo

EACP_DEMO(WebViewDragOut)
{
    return eacp::Apps::run<MyApp>();
}
